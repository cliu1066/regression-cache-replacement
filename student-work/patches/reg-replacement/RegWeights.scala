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
  private lazy val models: Seq[RegModel] =
    Seq(linregmixed, linregmcf, polymcf, polymixed, ranklin, rankpoly)

  def has(name: String): Boolean = models.exists(_.name == name)

  def model(name: String): RegModel =
    models.find(_.name == name).getOrElse(throw new IllegalArgumentException(
      s"unknown Reg model '$name' (have: ${models.map(_.name).mkString(", ")})"))
}
