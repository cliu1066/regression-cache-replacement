package freechips.rocketchip.util

/** Trained models for LinRegReplacement. Policy string: "<name>-int8" or "<name>-fp32".
  *
  * The hardware scores raw counter values. The notebook trains on
  * StandardScaler features z = (x - mean) / scale, so
  *   w * z = (w / scale) * x - w * mean / scale.
  * The second part is the same for every way in a set and cannot change the
  * victim, so a standardized weight becomes the raw weight w / scale (see
  * `fromStandardized`). That costs no hardware, only the constants change.
  */
object LinRegWeights {

  // StandardScaler from training notebook's cross-workload cell
  val featureMean: Map[String, Double] = Map(
    "recency"      -> 248.86447355729396,
    "frequency"    -> 0.28400774620542285,
    "age"          -> 249.28707178842868,
    "lru_rank"     -> 3.5,
    "last_reuse"   -> 254.96678554734163,
    "set_pressure" -> 14.703940127668941)
  val featureScale: Map[String, Double] = Map(
    "recency"      -> 36.30485816084995,
    "frequency"    -> 0.4901663096305248,
    "age"          -> 35.3941993577958,
    "lru_rank"     -> 2.29128784747792,
    "last_reuse"   -> 2.1739069670307183,
    "set_pressure" -> 1.2018949401577046)

  // Standardized weights on single features -> raw weights (w / scale).
  def fromStandardized(stdTerms: Seq[(String, Double)]): Seq[(String, Double)] =
    stdTerms.map { case (feature, w) =>
      val scale = featureScale.getOrElse(feature,
        throw new IllegalArgumentException(s"no StandardScaler scale_ for '$feature'"))
      require(scale > 0, s"scale_ for '$feature' must be > 0")
      feature -> w / scale
    }

  // ---------------------------------------------------------------------------
  // 5 feature cross-workload model (alpha = 0.01, intercept 12.698670, dropped).
  // The target is log2(future_reuse + 1), the predicted time to the next use,
  // so the way with the HIGHEST score is evicted (Belady).
  // Raw weights: frequency +0.590157, age -0.000538, lru_rank -0.143643,
  // last_reuse +0.010527, set_pressure +0.053780 (constant per set, dropped).
  // int8: frequency 127, lru_rank -31, last_reuse 2; age rounds to 0.
  lazy val linreg5raw = LinRegModel(
    name  = "linreg5raw",
    terms = fromStandardized(Seq(
      "frequency"    ->  0.289275,
      "age"          -> -0.019032,
      "lru_rank"     -> -0.329128,
      "last_reuse"   ->  0.022885,
      "set_pressure" ->  0.064638)),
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
