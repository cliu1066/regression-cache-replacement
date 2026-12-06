package freechips.rocketchip.util

import chisel3._
import chisel3.util._

/** A per-set ReplacementPolicy that also watches every access.
  *
  * The DCache (hooked by reg-replacement/apply.sh) calls observe() once at
  * elaboration, with the signals of the access that updates the replacement
  * state this cycle: the same s2 condition the exact-fill patch uses, so every
  * cacheable access is seen exactly once (a miss is seen when its replay hits
  * the refilled line).
  */
trait SampledReplacement { this: ReplacementPolicy =>
  /** valid: an access touches the cache this cycle; idx: its set index;
    * line: its physical line address (paddr >> blockOffBits). */
  def observe(valid: Bool, idx: UInt, line: UInt): Unit
}

/** Sampler-based set dueling between true LRU (policy A) and a RegModel (policy B).
  *
  * Real sets keep one copy of the model's counters (the same state as
  * RegReplacement); both policies read it, only the victim choice differs:
  *   A: an empty way, else the way with lru_rank = ways - 1 (true LRU)
  *   B: an empty way, else the model's victim
  * nShadow sets, spread evenly (0, nSets/nShadow, ...), get two shadow copies
  * each: tags plus the same counter state, one run by A and one by B, no data.
  * Every access to a sampled set also accesses both of its shadows. A shadow
  * miss in A only moves PSEL up, in B only moves it down (saturating). All real
  * sets use B while PSEL is above its midpoint, otherwise A. No real set is a
  * leader, so none is stuck running the losing policy.
  *
  * Matches scripts/dpc3/l1d_replay.py sampled_duel() (PSEL starts at the
  * midpoint, 2^(bits-1); B is used while PSEL > midpoint).
  *
  * Debug: run the simulator with +duel_trace=1 to print every change of the
  * policy in use.
  */
class RegDuelReplacement(n_ways: Int, model: RegModel, fp32: Boolean, val nShadow: Int, val pselBits: Int)
    extends RegReplacement(n_ways, model, fp32) with SampledReplacement {
  require(nShadow >= 1 && isPow2(nShadow), "nShadow must be a power of two")
  require(pselBits >= 2, "PSEL needs at least 2 bits")

  private val pselMax = (1 << pselBits) - 1
  private val pselMid = (pselMax + 1) / 2
  private val psel    = RegInit(pselMid.U(pselBits.W))
  /** Real sets follow the model (B) while true, LRU (A) otherwise. */
  val useModel: Bool = psel > pselMid.U
  private var hooked = false

  override def get_replace_way(state: UInt): UInt = {
    require(hooked, s"${model.name}: duel policy needs the DCache sampler hook (run reg-replacement/apply.sh)")
    Mux(useModel, modelVictim(state), lruVictim(state))
  }

  /** One shadow copy of a set: tags + replacement state. Returns true on a miss. */
  private def shadow(en: Bool, tag: UInt, lru: Boolean): Bool = {
    val tags   = Reg(Vec(n_ways, UInt(tag.getWidth.W)))
    val state  = RegInit(0.U(nBits.W))
    val valids = wayValid(state)
    val hitVec = VecInit((0 until n_ways).map(i => valids(i) && tags(i) === tag)).asUInt
    val hit    = hitVec.orR
    val way    = Mux(hit, OHToUInt(hitVec), if (lru) lruVictim(state) else modelVictim(state))
    when (en) {
      state := get_next_state_touch(state, way, !hit, false.B)
      when (!hit) { tags(way) := tag }
    }
    en && !hit
  }

  def observe(valid: Bool, idx: UInt, line: UInt): Unit = {
    require(!hooked, "observe() must be called once")
    hooked = true
    val idxBits = idx.getWidth
    val nSets   = 1 << idxBits
    require(nShadow <= nSets, s"$nShadow shadow sets but only $nSets sets")
    require(line.getWidth > idxBits, "line address narrower than the set index")
    val tag = line(line.getWidth - 1, idxBits)

    val sampled = (0 until nShadow).map(_ * (nSets / nShadow))
    val ens = sampled.map(s => valid && idx === s.U)
    val misses = ens.map(en => (shadow(en, tag, lru = true), shadow(en, tag, lru = false)))
    val missA = misses.map(_._1).reduce(_ || _)
    val missB = misses.map(_._2).reduce(_ || _)
    when (missA && !missB && psel =/= pselMax.U) { psel := psel + 1.U }
      .elsewhen (missB && !missA && psel =/= 0.U) { psel := psel - 1.U }

    // +duel_trace=1: every policy switch. +duel_trace=2: also every access to a
    // sampled set (PSEL before the update); scripts/isp/check_duel_trace.py
    // compares it with the replay.
    val traceLevel = PlusArg("duel_trace", default = 0,
      docstring = "1: print set-dueling policy switches, 2: also every sampled access (reg-replacement duel)")
    val cycle    = RegInit(0.U(64.W))
    cycle := cycle + 1.U
    val wasModel = RegNext(useModel, false.B)
    when (traceLevel =/= 0.U && useModel =/= wasModel) {
      printf("[duel] cycle=%d use_model=%d psel=%d\n", cycle, useModel, psel)
    }
    when (traceLevel >= 2.U && ens.reduce(_ || _)) {
      printf("[duel-access] cycle=%d set=%d line=0x%x missA=%d missB=%d psel=%d\n",
        cycle, idx, line, missA, missB, psel)
    }

    println(s"[RegDuel] ${model.name}-${if (fp32) "fp32" else "int8"}: sampler duel vs LRU, " +
      s"shadow sets ${sampled.mkString(",")} of $nSets, $pselBits-bit PSEL, " +
      s"${2 * nShadow * n_ways * (tag.getWidth + wayBitsForReport)} shadow state bits")
  }

  // Per-way counter bits, for the elaboration report.
  private def wayBitsForReport: Int = nBits / n_ways
}
