package freechips.rocketchip.util

object LinRegWeights {
  // lru_rank: 0 = most recently used
  val lruRankZeroIsMru = true
  // Evict the LOWEST score. lru_rank has the largest weight and it is negative,
  // so with 0 = MRU the score falls as a line gets older; frequency (+) raises it.
  val evictHighest     = false

  // 5 features
  lazy val linreg5: LinRegModel = LinRegModel(
    name             = "linreg5",
    features         = Seq("frequency", "age", "lru_rank", "last_reuse", "set_pressure"),
    rawWeights       = Seq(0.289275, -0.019032, -0.329128, 0.022885, 0.064638),
    evictHighest     = evictHighest,
    lruRankZeroIsMru = lruRankZeroIsMru)

  // 2 features
  lazy val linreg2: LinRegModel = LinRegModel(
    name             = "linreg2",
    features         = Seq("frequency", "lru_rank"),
    rawWeights       = Seq(0.187185, -0.239058),
    evictHighest     = evictHighest,
    lruRankZeroIsMru = lruRankZeroIsMru)

  def model(name: String): LinRegModel = name match {
    case "linreg5" => linreg5
    case "linreg2" => linreg2
    case other    => throw new IllegalArgumentException(s"unknown LinReg model '$other' (have: linreg5, linreg2)")
  }
}

// BEGIN GENERATED NOTEBOOK WEIGHTS
object NotebookWeights {
  // Each pair keeps a term beside its coefficient, so their order cannot drift.
  // A space means multiplication: recency lru_rank = recency * lru_rank.
  private val linregMcfFrequencyTerms: Seq[(String, Double)] = Seq(
    "frequency"                  -> -1.0)

  private lazy val linreg_mcf_frequency: NotebookModel = NotebookModel(
    name = "linreg_mcf_frequency",
    features = linregMcfFrequencyTerms.map { case (term, _) => term },
    rawWeights = linregMcfFrequencyTerms.map { case (_, weight) => weight },
    evictHighest = false,
    lruRankZeroIsMru = true)

  // APPROXIMATION: printed standardized coefficients used as RAW weights; no scaler correction.
  private val linregMixedPolyApproxTerms: Seq[(String, Double)] = Seq(
    "lru_rank"                   -> -0.001853,
    "recency lru_rank"           -> -0.156750,
    "frequency lru_rank"         -> 0.190276,
    "frequency set_pressure"     -> 0.048178,
    "age lru_rank"               -> -0.140587)

  private lazy val linreg_mixed_poly_approx: NotebookModel = NotebookModel(
    name = "linreg_mixed_poly_approx",
    features = linregMixedPolyApproxTerms.map { case (term, _) => term },
    rawWeights = linregMixedPolyApproxTerms.map { case (_, weight) => weight },
    evictHighest = false,
    lruRankZeroIsMru = true)

  // APPROXIMATION: printed standardized coefficients used as RAW weights; no scaler correction.
  private val linregMcfPolyApproxTerms: Seq[(String, Double)] = Seq(
    "recency frequency"          -> -0.020945,
    "frequency lru_rank"         -> -0.000300)

  private lazy val linreg_mcf_poly_approx: NotebookModel = NotebookModel(
    name = "linreg_mcf_poly_approx",
    features = linregMcfPolyApproxTerms.map { case (term, _) => term },
    rawWeights = linregMcfPolyApproxTerms.map { case (_, weight) => weight },
    evictHighest = false,
    lruRankZeroIsMru = true)

  def hasModel(name: String): Boolean = Set(
    "linreg_mcf_frequency",
    "linreg_mixed_poly_approx",
    "linreg_mcf_poly_approx").contains(name)

  def model(name: String): NotebookModel = name match {
    case "linreg_mcf_frequency" => linreg_mcf_frequency
    case "linreg_mixed_poly_approx" => linreg_mixed_poly_approx
    case "linreg_mcf_poly_approx" => linreg_mcf_poly_approx
    case other => throw new IllegalArgumentException(s"unknown LinReg model: $other")
  }
}
