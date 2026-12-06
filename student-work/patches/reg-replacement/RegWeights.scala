package freechips.rocketchip.util

/** Trained models for RegReplacement. Policy string: "<name>-int8" or "<name>-fp32".
  *
  * Raw/unscaled weights for hardware counters
  */
object RegWeights {

  // ---------------------------------------------------------------------------
  // 5 feature cross-workload model, raw (unscaled) weights.
  // The target is log2(future_reuse + 1), the predicted time to the next use,
  // so the way with the HIGHEST score is evicted (Belady).
  // Intercept +9.693023 and recency (-0) are dropped: the intercept is the same
  // for every way, and set_pressure is constant per set (dropped in hardware).
  // int8: frequency 127, lru_rank -31, last_reuse 2; age rounds to 0.
  lazy val linregmixed = RegModel(
    name  = "linregmixed",
    terms = Seq(
      "frequency"    ->  0.59015586268346587,
      "age"          -> -0.00053772413093836297,
      "lru_rank"     -> -0.14364305562838717,
      "last_reuse"   ->  0.010527064924660679,
      "set_pressure" ->  0.053780466216022359),
    evictHighest = true)

  // ---------------------------------------------------------------------------
  // Trained on mcf only, raw (unscaled) weights, same target as linregmixed, so
  // the HIGHEST score is evicted. Intercepts (+13.05) and zero-weight terms are
  // dropped.

  // Linear, frequency only: score = -0.024550 * frequency, so the way with the
  // FEWEST hits is evicted. int8: frequency -127.
  lazy val linregmcf = RegModel(
    name  = "linregmcf",
    terms = Seq("frequency" -> -0.024549853358305378),
    evictHighest = true)

  // Degree-2 polynomial. A space in a term means multiplication:
  // "recency frequency" = recency * frequency.
  // int8: recency frequency -127, frequency lru_rank -123.
  lazy val polymcf = RegModel(
    name  = "polymcf",
    terms = Seq(
      "recency frequency"  -> -9.7960773059238427e-05,
      "frequency lru_rank" -> -9.4682220326050223e-05),
    evictHighest = true)

  // ---------------------------------------------------------------------------
  // Degree-2 polynomial, cross-workload, raw (unscaled) weights, same target as
  // linregmixed, so the HIGHEST score is evicted. Intercept +11.141 and
  // zero-weight terms are dropped.
  // int8: lru_rank -25, frequency^2 -127, frequency lru_rank 120,
  // frequency set_pressure 15. The other four round to 0 and are dropped in int8
  // even though last_reuse^2 can add up to ~1.5 to the score (fp32 keeps them).
  lazy val polymixed = RegModel(
    name  = "polymixed",
    terms = Seq(
      "lru_rank"                -> -0.033909501427502022,
      "recency lru_rank"        -> -0.00031990699375459143,
      "frequency^2"             -> -0.1733647610211996,
      "frequency lru_rank"      ->  0.16412157256027535,
      "frequency set_pressure"  ->  0.019973306588523785,
      "age lru_rank"            -> -0.00031727422201567379,
      "last_reuse^2"            ->  2.3251842412773604e-05,
      "last_reuse set_pressure" ->  0.00014261959250777578),
    evictHighest = true)

  // ---------------------------------------------------------------------------
  // Per-set ranking models: trained with a pairwise ranking loss over the ways
  // of each set instead of regression on log2(future_reuse + 1). Raw weights,
  // no intercept, the HIGHEST score is evicted.

  // Linear, L1 lambda 1e-5 (validation accuracy 91.60%).
  // int8: frequency 127, lru_rank -10, last_reuse 3; recency and age round to 0.
  lazy val ranklin = RegModel(
    name  = "ranklin",
    terms = Seq(
      "recency"    ->  0.0012885651178707726,
      "frequency"  ->  2.2824794060913725,
      "age"        -> -0.0034885497860119015,
      "lru_rank"   -> -0.17997498322968922,
      "last_reuse" ->  0.047097685093712677),
    evictHighest = true)

  // Degree-2 polynomial, L1 lambda 1e-3 (validation accuracy 91.76%).
  // int8: lru_rank -56, frequency^2 -127, frequency lru_rank 4,
  // frequency set_pressure 42, lru_rank^2 8, lru_rank set_pressure -2;
  // age and last_reuse^2 round to 0 (fp32 keeps them).
  lazy val rankpoly = RegModel(
    name  = "rankpoly",
    terms = Seq(
      "age"                    -> -5.3815271405565901e-05,
      "lru_rank"               -> -0.31688499886458843,
      "frequency^2"            -> -0.7192460139291611,
      "frequency lru_rank"     ->  0.025343181245237458,
      "frequency set_pressure" ->  0.23742777920648053,
      "lru_rank^2"             ->  0.043982303960407768,
      "lru_rank set_pressure"  -> -0.013910659984142822,
      "last_reuse^2"           ->  8.3037407107940429e-05),
    evictHighest = true)

  // ---------------------------------------------------------------------------
  // DPC-3 linear models, one per Chipyard test group (scripts/dpc3/).
  // ChampSim LLC access logs (2048 sets x 8 ways, LRU, 1M warmup + 10M sim
  // instructions per trace) replayed into eviction decisions; target
  // log2(1 + future_reuse) capped at a 10,000-event horizon; OLS with every
  // benchmark weighted equally. Raw (unscaled) weights; HIGHEST score is evicted.
  // lru_rank uses the hardware convention (0 = most recently used).
  // Traces with no evictions (400.perlbench-50B, 403.gcc-48B, 410.bwaves-945B)
  // contribute no rows. Fit report: scripts/dpc3/dpc3_models.json.

  // dpc3stream: vvadd, memcpy, mm, multiply: streaming/regular arrays, numeric reuse.
  // Trained on 410.bwaves, 433.milc, 470.lbm, 459.GemsFDTD (segments: bwaves 2; milc 3; lbm 1; GemsFDTD 6).
  // Intercept +13.080483 dropped; set_pressure is constant per set (dropped in hardware).
  // int8: recency 2, frequency -127, age -2, lru_rank -96, last_reuse 2.
  lazy val dpc3stream = RegModel(
    name  = "dpc3stream",
    terms = Seq(
      "recency"      ->  0.001315494743399671,
      "frequency"    -> -0.10084707631092792,
      "age"          -> -0.0013529463705844083,
      "lru_rank"     -> -0.07589087624917594,
      "last_reuse"   ->  0.0016980075098670115,
      "set_pressure" ->  0.031407296279225019),
    evictHighest = true)

  // dpc3irreg: spmv: irregular, data-dependent accesses.
  // Trained on 429.mcf, 445.gobmk, 450.soplex (segments: mcf 5; gobmk 4; soplex 2).
  // Intercept +13.241930 dropped; set_pressure is constant per set (dropped in hardware).
  // int8: recency 2, frequency 127, age -5, lru_rank -115, last_reuse 2.
  lazy val dpc3irreg = RegModel(
    name  = "dpc3irreg",
    terms = Seq(
      "recency"      ->  0.0010112144637642907,
      "frequency"    ->  0.06171053641562415,
      "age"          -> -0.0025433217551470233,
      "lru_rank"     -> -0.056061384259703313,
      "last_reuse"   ->  0.00090279255057010223,
      "set_pressure" -> -0.027041176861739607),
    evictHighest = true)

  // dpc3branch: qsort, rsort: branching, comparisons, less-regular access.
  // Trained on 403.gcc, 400.perlbench, 445.gobmk, 450.soplex (segments: gcc 2; perlbench 1; gobmk 4; soplex 2).
  // Intercept +13.179763 dropped; set_pressure is constant per set (dropped in hardware).
  // int8: recency 0, frequency 127, age -1, lru_rank -98, last_reuse 0; recency, last_reuse round to 0 (fp32 keeps them).
  lazy val dpc3branch = RegModel(
    name  = "dpc3branch",
    terms = Seq(
      "recency"      ->  0.00021944303373549968,
      "frequency"    ->  0.10089897417874756,
      "age"          -> -0.0010493608802549159,
      "lru_rank"     -> -0.077844471815613714,
      "last_reuse"   -> -0.00020904885288882714,
      "set_pressure" -> -0.10065872306504328),
    evictHighest = true)

  // ---------------------------------------------------------------------------
  // L1D-matched DPC-3 linear models (scripts/dpc3/train_l1d.py). ChampSim L1D
  // access logs at Rocket's geometry (32 sets x 8 ways, LRU, 1M warmup + 10M sim
  // instructions per trace), replayed with RegReplacement's exact counter rules.
  // Target log2(1 + set accesses to next use), capped at 1024; OLS with every
  // benchmark weighted equally. Raw weights; HIGHEST score is evicted.
  // Per-benchmark replay results for every model: scripts/dpc3/l1d_eval.md.

  // l1dstream: vvadd, memcpy, mm, multiply. Trained on 410.bwaves, 433.milc, 470.lbm, 459.GemsFDTD.
  // Replayed misses vs LRU on its training benchmarks (fp32): bwaves +5.2%; milc +0.1%; lbm +4.5%; GemsFDTD +4.2%.
  // Intercept +7.164162 dropped; set_pressure is constant per set (dropped in hardware).
  // int8: recency 19, frequency 97, age -16, lru_rank 127, last_reuse -3.
  lazy val l1dstream = RegModel(
    name  = "l1dstream",
    terms = Seq(
      "recency"      ->  0.027869936236642075,
      "frequency"    ->  0.13848246168934325,
      "age"          -> -0.023405945098508268,
      "lru_rank"     ->  0.18204344558190838,
      "last_reuse"   -> -0.0047595751432065216,
      "set_pressure" ->  0.036399298649442843),
    evictHighest = true)

  // l1dirreg: spmv. Trained on 429.mcf, 445.gobmk, 450.soplex.
  // Replayed misses vs LRU on its training benchmarks (fp32): mcf -0.9%; gobmk +6.5%; soplex -0.1%.
  // Intercept +7.635771 dropped; set_pressure is constant per set (dropped in hardware).
  // int8: recency 16, frequency 19, age -13, lru_rank 127, last_reuse 1.
  lazy val l1dirreg = RegModel(
    name  = "l1dirreg",
    terms = Seq(
      "recency"      ->  0.018104916401307299,
      "frequency"    ->  0.021570134222273926,
      "age"          -> -0.015053455453835747,
      "lru_rank"     ->  0.14791447978392139,
      "last_reuse"   ->  0.00070087541881503485,
      "set_pressure" ->  0.031906152454319985),
    evictHighest = true)

  // l1dbranch: qsort, rsort. Trained on 403.gcc, 400.perlbench, 445.gobmk, 450.soplex.
  // Replayed misses vs LRU on its training benchmarks (fp32): gcc -3.2%; perlbench -2.8%; gobmk +7.0%; soplex -0.1%.
  // Intercept +7.650043 dropped; set_pressure is constant per set (dropped in hardware).
  // int8: recency 15, frequency 49, age -14, lru_rank 127, last_reuse 0; last_reuse round to 0 (fp32 keeps them).
  lazy val l1dbranch = RegModel(
    name  = "l1dbranch",
    terms = Seq(
      "recency"      ->  0.018736555440935221,
      "frequency"    ->  0.06041131479087939,
      "age"          -> -0.017177706805983295,
      "lru_rank"     ->  0.15550267622594419,
      "last_reuse"   ->  0.00053054901407456785,
      "set_pressure" -> -0.0057691889868132949),
    evictHighest = true)

  // ---------------------------------------------------------------------------
  private lazy val models: Seq[RegModel] =
    Seq(linregmixed, linregmcf, polymcf, polymixed, ranklin, rankpoly,
        dpc3stream, dpc3irreg, dpc3branch,
        l1dstream, l1dirreg, l1dbranch)

  def has(name: String): Boolean = models.exists(_.name == name)

  def model(name: String): RegModel =
    models.find(_.name == name).getOrElse(throw new IllegalArgumentException(
      s"unknown Reg model '$name' (have: ${models.map(_.name).mkString(", ")})"))
}
