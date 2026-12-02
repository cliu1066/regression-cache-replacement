package chipyard

import org.chipsalliance.cde.config._

// 5 features: frequency, age, lru_rank, last_reuse, set_pressure
class LinReg5Int8Config extends Config(new WithDCachePolicyExact("linreg5-int8") ++ new LargeL1Config)
class LinReg5Fp32Config extends Config(new WithDCachePolicyExact("linreg5-fp32") ++ new LargeL1Config)

// 2 features: frequency, lru_rank
class LinReg2Int8Config extends Config(new WithDCachePolicyExact("linreg2-int8") ++ new LargeL1Config)
class LinReg2Fp32Config extends Config(new WithDCachePolicyExact("linreg2-fp32") ++ new LargeL1Config)

// BEGIN GENERATED NOTEBOOK CONFIGS
import freechips.rocketchip.subsystem._
import freechips.rocketchip.rocket._

// Shared comparison geometry: 32 sets * 8 ways * 64 bytes = 16 KiB D-cache.
// LargeL1Config continues to supply the instruction-cache configuration.
class WithLinReg8WayDCache extends Config((site, here, up) => {
  case TilesLocated(InSubsystem) => up(TilesLocated(InSubsystem), site) map {
    case tile: RocketTileAttachParams =>
      tile.copy(tileParams = tile.tileParams.copy(
        dcache = tile.tileParams.dcache.map { cache =>
          cache.copy(nWays = 8, nSets = 32)
        }))
    case other => other
  }
})

class LinReg8WayBaseConfig extends Config(
  new WithLinReg8WayDCache ++
  new LargeL1Config)

// Baselines use exactly the same D-cache geometry as the added models.
class LinRegLru8WayConfig extends Config(
  new WithDCachePolicyExact("lru") ++
  new LinReg8WayBaseConfig)

class LinRegExactLru8WayConfig extends Config(
  new WithDCachePolicyExact("lru-exact") ++
  new LinReg8WayBaseConfig)

class LinRegRandom8WayConfig extends Config(
  new WithDCachePolicyExact("random") ++
  new LinReg8WayBaseConfig)

// Eight-way versions of the original learned policies. Keeping these here
// avoids creating a separate config source in the container at run time.
class LinReg2Int8EightWayConfig extends Config(
  new WithDCachePolicyExact("linreg2-int8") ++
  new LinReg8WayBaseConfig)

class LinReg2Fp32EightWayConfig extends Config(
  new WithDCachePolicyExact("linreg2-fp32") ++
  new LinReg8WayBaseConfig)

class LinReg5Int8EightWayConfig extends Config(
  new WithDCachePolicyExact("linreg5-int8") ++
  new LinReg8WayBaseConfig)

class LinReg5Fp32EightWayConfig extends Config(
  new WithDCachePolicyExact("linreg5-fp32") ++
  new LinReg8WayBaseConfig)

// Frequency-only score, int8; model key: linreg_mcf_frequency.
class LinRegMcfFrequencyInt8Config extends Config(
  new WithDCachePolicyExact("linreg_mcf_frequency-int8") ++
  new LinReg8WayBaseConfig)

// Frequency-only score, fp32; model key: linreg_mcf_frequency.
class LinRegMcfFrequencyFp32Config extends Config(
  new WithDCachePolicyExact("linreg_mcf_frequency-fp32") ++
  new LinReg8WayBaseConfig)

// Approximate polynomial score, int8; model key: linreg_mixed_poly_approx.
class LinRegMixedPolyApproxInt8Config extends Config(
  new WithDCachePolicyExact("linreg_mixed_poly_approx-int8") ++
  new LinReg8WayBaseConfig)

// Approximate polynomial score, fp32; model key: linreg_mixed_poly_approx.
class LinRegMixedPolyApproxFp32Config extends Config(
  new WithDCachePolicyExact("linreg_mixed_poly_approx-fp32") ++
  new LinReg8WayBaseConfig)

// Approximate polynomial score, int8; model key: linreg_mcf_poly_approx.
class LinRegMcfPolyApproxInt8Config extends Config(
  new WithDCachePolicyExact("linreg_mcf_poly_approx-int8") ++
  new LinReg8WayBaseConfig)

// Approximate polynomial score, fp32; model key: linreg_mcf_poly_approx.
class LinRegMcfPolyApproxFp32Config extends Config(
  new WithDCachePolicyExact("linreg_mcf_poly_approx-fp32") ++
  new LinReg8WayBaseConfig)
