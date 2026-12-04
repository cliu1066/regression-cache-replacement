package chipyard

import org.chipsalliance.cde.config._
import freechips.rocketchip.subsystem._
import freechips.rocketchip.rocket._

// All configs share one D$ geometry: 32 sets * 8 ways * 64 bytes = 16 KiB,
// the same capacity as LargeL1Config but 8-way, matching the training traces.
// LargeL1Config still supplies the instruction cache configuration.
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

// Baselines
class LinRegLru8WayConfig extends Config(
  new WithDCachePolicyExact("lru") ++ 
  new LinReg8WayBaseConfig)

class LinRegExactLru8WayConfig extends Config(
  new WithDCachePolicyExact("lru-exact") ++ 
  new LinReg8WayBaseConfig)

class LinRegRandom8WayConfig extends Config(
  new WithDCachePolicyExact("random") ++ 
  new LinReg8WayBaseConfig)


// 5 feature LinReg, scaler folded into the weights, evicts highest score
class LinReg5RawInt8EightWayConfig extends Config(
  new WithDCachePolicyExact("linreg5raw-int8") ++ 
  new LinReg8WayBaseConfig)

class LinReg5RawFp32EightWayConfig extends Config(
  new WithDCachePolicyExact("linreg5raw-fp32") ++ 
  new LinReg8WayBaseConfig)


// MCF frequency-only model
class LinRegMcfFrequencyInt8Config extends Config(
  new WithDCachePolicyExact("linreg_mcf_frequency-int8") ++ 
  new LinReg8WayBaseConfig)

class LinRegMcfFrequencyFp32Config extends Config(
  new WithDCachePolicyExact("linreg_mcf_frequency-fp32") ++ 
  new LinReg8WayBaseConfig)


// Polynomial approximations
class LinRegMixedPolyApproxInt8Config extends Config(
  new WithDCachePolicyExact("linreg_mixed_poly_approx-int8") ++ 
  new LinReg8WayBaseConfig)

class LinRegMixedPolyApproxFp32Config extends Config(
  new WithDCachePolicyExact("linreg_mixed_poly_approx-fp32") ++ 
  new LinReg8WayBaseConfig)

class LinRegMcfPolyApproxInt8Config   extends Config(
  new WithDCachePolicyExact("linreg_mcf_poly_approx-int8") ++ 
  new LinReg8WayBaseConfig)

class LinRegMcfPolyApproxFp32Config   extends Config(
  new WithDCachePolicyExact("linreg_mcf_poly_approx-fp32") ++ 
  new LinReg8WayBaseConfig)
