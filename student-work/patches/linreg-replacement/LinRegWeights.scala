package freechips.rocketchip.util

/** Trained models for LinRegReplacement. Policy string: "<name>-int8" or "<name>-fp32".
  *
  * Raw/unscaled weights for hardware counters
  */
object LinRegWeights {

  // ---------------------------------------------------------------------------
  // 5 feature cross-workload model, raw (unscaled) weights.
  // The target is log2(future_reuse + 1), the predicted time to the next use,
  // so the way with the HIGHEST score is evicted (Belady).
  // Intercept +9.693023 and recency (-0) are dropped: the intercept is the same
  // for every way, and set_pressure is constant per set (dropped in hardware).
  // int8: frequency 127, lru_rank -31, last_reuse 2; age rounds to 0.
  lazy val linreg5raw = LinRegModel(
    name  = "linreg5raw",
    terms = Seq(
      "frequency"    ->  0.59015586268346587,
      "age"          -> -0.00053772413093836297,
      "lru_rank"     -> -0.14364305562838717,
      "last_reuse"   ->  0.010527064924660679,
      "set_pressure" ->  0.053780466216022359),
    evictHighest = true)

  // ---------------------------------------------------------------------------
  // The models below are kept as they were run in allmods. They still evict the
  // LOWEST score, the notebook's original (inverted) rule, and the polynomial
  // ones use standardized coefficients as raw weights (no scaler correction).

  // Trained on mcf (alpha = 0.1): frequency only. The sign is all that matters
  // with one term, so the weight is -1.
  lazy val linregMcfFrequency = LinRegModel(
    name  = "linreg_mcf_frequency",
    terms = Seq("frequency" -> -1.0),
    evictHighest = false)

  // APPROXIMATION: degree-2 polynomial, cross-workload. A space in a term means
  // multiplication: "recency lru_rank" = recency * lru_rank.
  lazy val linregMixedPolyApprox = LinRegModel(
    name  = "linreg_mixed_poly_approx",
    terms = Seq(
      "lru_rank"               -> -0.001853,
      "recency lru_rank"       -> -0.156750,
      "frequency lru_rank"     ->  0.190276,
      "frequency set_pressure" ->  0.048178,
      "age lru_rank"           -> -0.140587),
    evictHighest = false)

  // APPROXIMATION: degree-2 polynomial, trained on mcf.
  lazy val linregMcfPolyApprox = LinRegModel(
    name  = "linreg_mcf_poly_approx",
    terms = Seq(
      "recency frequency"  -> -0.020945,
      "frequency lru_rank" -> -0.000300),
    evictHighest = false)

  // ---------------------------------------------------------------------------
  private lazy val models: Seq[LinRegModel] =
    Seq(linreg5raw, linregMcfFrequency, linregMixedPolyApprox, linregMcfPolyApprox)

  def model(name: String): LinRegModel =
    models.find(_.name == name).getOrElse(throw new IllegalArgumentException(
      s"unknown LinReg model '$name' (have: ${models.map(_.name).mkString(", ")})"))
}
