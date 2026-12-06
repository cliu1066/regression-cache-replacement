package freechips.rocketchip.util

import chisel3._
import chisel3.util._

/** Linear-regression L1 D$ replacement policy.
  *
  * A model is a list of terms, each with a weight on RAW hardware values:
  *   score(way) = sum_t  w_t * term_t(way)
  * A term is one feature ("frequency") or the product of two ("frequency lru_rank").
  * Models and raw weights live in RegWeights.scala.
  *
  * Victim: an invalid (never filled) way if there is one, lowest index first;
  * otherwise the way with the highest score (evictHighest) or the lowest.
  * Ties go to the lower way.
  *
  * Features, all per way unless noted. Counters saturate at their maximum.
  *   recency       0-255  set accesses since this line was last touched
  *   frequency     0-15   hits since this line was loaded
  *   age           0-255  set accesses since this line was loaded
  *   lru_rank      0..ways-1, 0 = most recently used
  *   last_reuse    0-255  set accesses between this line's two most recent
  *                        touches; 255 = not reused yet
  *   set_pressure  0-15   per set: misses in the current 256-access window
  *                        (tumbling window)
  *
  * Terms that use only set_pressure add the same amount to every way, so they
  * cannot change the victim; they are dropped, and set_pressure is stored only
  * when another term multiplies it. Only the counters a model needs are stored.
  * The exact-fill DCache patch reports insertions (isInsert), so the
  * "since loaded" counters reset exactly.
  *
  * Arithmetic:
  *   int8 : weights scaled so the largest |w| is 127, rounded; exact integer
  *          multiply-add and compare.
  *   fp32 : IEEE single precision with HardFloat. A product whose input is at
  *          most 8 bits wide is a constant lookup table built at elaboration;
  *          wider products convert to fp32 and multiply. Products are added
  *          left to right and ways compared with HardFloat comparators.
  */
case class RegModel(
    name: String,
    terms: Seq[(String, Double)],   // (term, weight on raw values)
    evictHighest: Boolean) {
  require(terms.nonEmpty, s"$name: no terms")
  require(terms.map(_._1).distinct.size == terms.size, s"$name: duplicate terms")
  require(terms.forall { case (_, w) => !w.isNaN && !w.isInfinite && !w.toFloat.isInfinite },
    s"$name: weights must be finite")
  terms.foreach { case (t, _) => RegReplacement.factors(t) }   // validates term names
}

class RegReplacement(n_ways: Int, val model: RegModel, val fp32: Boolean)
    extends ReplacementPolicy with FillAwareReplacement {
  require(n_ways > 1 && isPow2(n_ways), "RegReplacement needs a power-of-two number of ways > 1")
  import RegReplacement._

  // ------------------------------------------------------------ the model
  // Terms that can change the victim, with their weights.
  private val activeTerms: Seq[(String, Double)] = {
    val varying = model.terms.filter { case (t, w) => w != 0.0 && !factors(t).forall(_ == "set_pressure") }
    if (fp32) varying
    else varying.filter { case (_, w) => int8(w, model) != 0 }
  }
  require(activeTerms.nonEmpty, s"${model.name}: no term can change the victim")
  private val termNames = activeTerms.map(_._1)
  private val needed    = termNames.flatMap(factors).toSet

  // ------------------------------------------------------- state layout
  // Per way, LSB first. "rank" is lru_rank stored XOR the way index, so the
  // all-zero reset state decodes to a valid order. "idle" is the recency
  // counter; last_reuse needs it too.
  private val rankBits  = log2Ceil(n_ways)
  private val storeIdle = needed("recency") || needed("last_reuse")
  private val wayFields: Seq[(String, Int)] =
    Seq("valid" -> 1, "rank" -> rankBits) ++
    (if (needed("frequency"))  Seq("frequency"  -> freqBits) else Nil) ++
    (if (needed("age"))        Seq("age"        -> timeBits) else Nil) ++
    (if (storeIdle)            Seq("idle"       -> timeBits) else Nil) ++
    (if (needed("last_reuse")) Seq("last_reuse" -> timeBits) else Nil)
  private val wayBits   = wayFields.map(_._2).sum
  private val usePress  = needed("set_pressure")
  // Above the ways: set_pressure miss count, then the window's access count.
  private val pressLsb  = n_ways * wayBits

  def nBits  = pressLsb + (if (usePress) pressBits + windowBits else 0)
  def perSet = true

  private type Way = Map[String, UInt]

  private def unpackWay(state: UInt, i: Int): Way = {
    val lsbs = wayFields.map(_._2).scanLeft(i * wayBits)(_ + _)
    wayFields.zip(lsbs).map { case ((name, bits), lsb) =>
      val raw = state(lsb + bits - 1, lsb)
      name -> (if (name == "rank") raw ^ i.U(rankBits.W) else raw)
    }.toMap
  }

  private def packWay(way: Way, i: Int): UInt =
    Cat(wayFields.reverse.map { case (name, bits) =>
      val v = fit(way(name), bits)
      if (name == "rank") v ^ i.U(rankBits.W) else v
    })

  private def pressure(state: UInt): UInt = state(pressLsb + pressBits - 1, pressLsb)
  private def window(state: UInt): UInt   = state(nBits - 1, pressLsb + pressBits)

  // ------------------------------------------------------- state update
  def get_next_state_touch(state: UInt, touch_way: UInt, isInsert: Bool, isWrite: Bool): UInt = {
    val ways  = (0 until n_ways).map(unpackWay(state, _))
    val tRank = Mux1H(UIntToOH(touch_way, n_ways), ways.map(_("rank")))

    val newWays = ways.zipWithIndex.map { case (w, i) =>
      val me     = touch_way === i.U
      val loaded = me && isInsert
      var n: Way = Map(
        "valid" -> (w("valid").asBool || loaded).asUInt,
        // Touched way becomes MRU; ways that were more recent move down one.
        "rank"  -> Mux(me, 0.U, Mux(w("rank") < tRank, w("rank") + 1.U, w("rank"))))
      if (needed("frequency"))
        n += "frequency" -> Mux(loaded, 0.U, Mux(me, satInc(w("frequency")), w("frequency")))
      if (needed("age"))
        n += "age" -> Mux(loaded, 0.U, satInc(w("age")))
      if (storeIdle)
        n += "idle" -> Mux(me, 0.U, satInc(w("idle")))
      if (needed("last_reuse"))
        // On a re-touch, the idle time just ended is the reuse distance.
        n += "last_reuse" -> Mux(loaded, maxTime.U, Mux(me, w("idle"), w("last_reuse")))
      packWay(n, i)
    }
    val wayPart = Cat(newWays.reverse)

    if (!usePress) wayPart
    else {
      // Every touch is one set access; an insertion is a miss.
      val p         = pressure(state)
      val acc       = window(state)
      val windowEnd = acc.andR                                     // 256th access
      val nextP     = Mux(windowEnd, isInsert.asUInt, Mux(isInsert, satInc(p), p))
      Cat(acc + 1.U, fit(nextP, pressBits), wayPart)               // acc wraps 255 -> 0
    }
  }

  def get_next_state(state: UInt, touch_way: UInt): UInt =
    get_next_state_touch(state, touch_way, false.B, false.B)

  // --------------------------------------------------- victim selection
  private def feature(name: String, w: Way, press: UInt): UInt = name match {
    case "recency"      => w("idle")
    case "lru_rank"     => w("rank")
    case "set_pressure" => press
    case other          => w(other)
  }

  private def termValue(term: String, w: Way, press: UInt): UInt =
    factors(term).map(feature(_, w, press)).reduce(_ * _)

  def get_replace_way(state: UInt): UInt = modelVictim(state)

  /** Ways holding a line (bit i = way i), from the per-way valid bits in `state`. */
  protected def wayValid(state: UInt): UInt =
    VecInit((0 until n_ways).map(unpackWay(state, _)("valid").asBool)).asUInt

  /** Victim under the model: an empty way first (lowest index), else the best score. */
  protected def modelVictim(state: UInt): UInt = {
    val ways   = (0 until n_ways).map(unpackWay(state, _))
    val press  = if (usePress) pressure(state) else 0.U
    val values = ways.map(w => termNames.map(termValue(_, w, press)))

    val scoredWay =
      if (fp32) pickWay(values.map(fp32Score), fp32Better)
      else      pickWay(values.map(int8Score), int8Better)

    val empty = ~wayValid(state)
    Mux(empty.orR, PriorityEncoder(empty), scoredWay)
  }

  /** Victim under true LRU from the same state: an empty way first, else the way
    * with lru_rank = ways - 1 (ranks are a permutation, so exactly one way). */
  protected def lruVictim(state: UInt): UInt = {
    val ways   = (0 until n_ways).map(unpackWay(state, _))
    val oldest = VecInit(ways.map(_("rank") === (n_ways - 1).U)).asUInt
    val empty  = ~wayValid(state)
    Mux(empty.orR, PriorityEncoder(empty), OHToUInt(oldest))
  }

  /** Reduce (score, way index) pairs to the victim; `better(b, a)` says b wins. */
  private def pickWay(scores: Seq[UInt], better: (UInt, UInt) => Bool): UInt = {
    val idx = (0 until n_ways).map(_.U(rankBits.W))
    (scores zip idx).reduce { (a, b) =>
      val takeB = better(b._1, a._1)   // strict, so ties keep the lower way
      (Mux(takeB, b._1, a._1), Mux(takeB, b._2, a._2))
    }._2
  }

  // int8: signed integer dot product.
  private val int8Weights = activeTerms.map { case (_, w) => int8(w, model) }

  private def int8Score(values: Seq[UInt]): UInt =
    (values zip int8Weights).map { case (v, w) => v.zext * w.S }.reduce(_ +& _).asUInt

  private def int8Better(b: UInt, a: UInt): Bool =
    if (model.evictHighest) b.asSInt > a.asSInt else b.asSInt < a.asSInt

  // fp32: recoded HardFloat values.
  private val fp32Weights = activeTerms.map { case (_, w) => w.toFloat }

  private def fp32Score(values: Seq[UInt]): UInt = {
    val products = (values zip fp32Weights).map { case (v, w) => fp32Product(v, w) }
    products.reduceLeft { (acc, p) =>
      val add = Module(new hardfloat.AddRecFN(8, 24))
      add.io.subOp          := false.B
      add.io.a              := acc
      add.io.b              := p
      add.io.roundingMode   := hardfloat.consts.round_near_even
      add.io.detectTininess := hardfloat.consts.tininess_afterRounding
      add.io.out
    }
  }

  private def fp32Product(v: UInt, w: Float): UInt =
    if (v.getWidth <= 8) {
      // Constant lookup table: w * v for every possible v, computed in fp32.
      val table = (0 until (1 << v.getWidth)).map(x => floatBits(w * x.toFloat).U(32.W))
      hardfloat.recFNFromFN(8, 24, VecInit(table)(v))
    } else {
      val toFloat = Module(new hardfloat.INToRecFN(v.getWidth, 8, 24))
      toFloat.io.signedIn       := false.B
      toFloat.io.in             := v
      toFloat.io.roundingMode   := hardfloat.consts.round_near_even
      toFloat.io.detectTininess := hardfloat.consts.tininess_afterRounding
      val mul = Module(new hardfloat.MulRecFN(8, 24))
      mul.io.a              := toFloat.io.out
      mul.io.b              := hardfloat.recFNFromFN(8, 24, floatBits(w).U(32.W))
      mul.io.roundingMode   := hardfloat.consts.round_near_even
      mul.io.detectTininess := hardfloat.consts.tininess_afterRounding
      mul.io.out
    }

  private def fp32Better(b: UInt, a: UInt): Bool = {
    val cmp = Module(new hardfloat.CompareRecFN(8, 24))
    cmp.io.a         := b
    cmp.io.b         := a
    cmp.io.signaling := false.B
    if (model.evictHighest) cmp.io.gt else cmp.io.lt
  }

  // ------------------------------------- unused ReplacementPolicy interface
  // Only the per-set path (DCache) is supported; these keep the interface.
  private val state_reg = RegInit(0.U(nBits.W))
  def state_read = WireDefault(state_reg)
  def access(touch_way: UInt): Unit = { state_reg := get_next_state(state_reg, touch_way) }
  def access(touch_ways: Seq[Valid[UInt]]): Unit =
    when (touch_ways.map(_.valid).reduce(_ || _)) { state_reg := get_next_state(state_reg, touch_ways) }
  def way  = get_replace_way(state_reg)
  def miss = {}
  def hit  = {}

  println(s"[RegReplacement] ${model.name}-${if (fp32) "fp32" else "int8"}: $n_ways ways, $nBits state bits/set, " +
    s"evict ${if (model.evictHighest) "highest" else "lowest"}, terms " +
    termNames.zip(if (fp32) fp32Weights.map(_.toString) else int8Weights.map(_.toString))
      .map { case (t, w) => s"$t=$w" }.mkString(", "))
  model.terms.map(_._1).filterNot(termNames.contains).foreach { t =>
    println(s"[RegReplacement]   dropped term '$t' (zero weight, rounds to 0 in int8, or set_pressure only)")
  }
}

object RegReplacement {
  val features   = Set("recency", "frequency", "age", "lru_rank", "last_reuse", "set_pressure")
  val freqBits   = 4   // frequency: 0-15
  val timeBits   = 8   // recency/idle, age, last_reuse: 0-255
  val maxTime    = (1 << timeBits) - 1
  val pressBits  = 4   // set_pressure: 0-15
  val windowBits = 8   // set_pressure window: 256 set accesses

  /** Base features in a term: "frequency" -> (frequency), "recency lru_rank" ->
    * (recency, lru_rank), "age^2" -> (age, age). Degree 1 or 2 only. */
  def factors(term: String): Seq[String] = {
    val fs = term.split(" ").toSeq.flatMap { token =>
      token.split("\\^") match {
        case Array(f)      => require(features(f), s"unknown feature '$f' in '$term'"); Seq(f)
        case Array(f, "2") => require(features(f), s"unknown feature '$f' in '$term'"); Seq(f, f)
        case _             => throw new IllegalArgumentException(s"unsupported term '$term'")
      }
    }
    require(fs.size <= 2, s"only degree 1 and 2 terms are supported: '$term'")
    fs
  }

  /** int8 weight: scaled so the model's largest varying |w| is 127. */
  def int8(w: Double, model: RegModel): Int = {
    val varying = model.terms.filterNot { case (t, _) => factors(t).forall(_ == "set_pressure") }.map(_._2)
    math.round(w / varying.map(math.abs).max * 127.0).toInt
  }

  /** True if `s` is "<model>-int8" or "<model>-fp32" for a model in
    * RegWeights. Replacement.fromString uses this to route the policy here. */
  def handles(s: String): Boolean = s match {
    case DuelString(n, rest) => n.toInt >= 1 && handles(rest)
    case _ =>
      val i = s.lastIndexOf('-')
      i > 0 && Set("int8", "fp32")(s.drop(i + 1)) && RegWeights.has(s.take(i))
  }

  /** "duel<n>-<model>-<int8|fp32>": sampler set dueling between true LRU and the
    * model, n shadow sets per policy (see RegDuelReplacement). */
  private val DuelString = """duel(\d+)-(.+)""".r
  val duelPselBits = 3

  /** Policy strings: "<model>-int8" or "<model>-fp32", e.g. "linregmixed-int8",
    * or "duel<n>-<model>-int8|fp32". Models are defined in RegWeights.scala. */
  def fromString(s: String, n_ways: Int): RegReplacement = s match {
    case DuelString(n, rest) =>
      val i = rest.lastIndexOf('-')
      require(i > 0 && Set("int8", "fp32")(rest.drop(i + 1)), s"policy '$s': expected duel<n>-<model>-int8|fp32")
      new RegDuelReplacement(n_ways, RegWeights.model(rest.take(i)), fp32 = rest.endsWith("-fp32"),
        nShadow = n.toInt, pselBits = duelPselBits)
    case _ => single(s, n_ways)
  }

  private def single(s: String, n_ways: Int): RegReplacement = {
    val i = s.lastIndexOf('-')
    require(i > 0, s"policy '$s': expected <model>-int8 or <model>-fp32")
    val (name, arith) = (s.take(i), s.drop(i + 1))
    require(arith == "int8" || arith == "fp32", s"policy '$s': precision must be int8 or fp32")
    new RegReplacement(n_ways, RegWeights.model(name), fp32 = arith == "fp32")
  }

  private def fit(v: UInt, bits: Int): UInt = if (v.getWidth >= bits) v(bits - 1, 0) else v.pad(bits)
  private def satInc(x: UInt): UInt = Mux(x.andR, x, x + 1.U)
  private def floatBits(f: Float): BigInt =
    BigInt(java.lang.Float.floatToRawIntBits(f).toLong & 0xffffffffL)
}
