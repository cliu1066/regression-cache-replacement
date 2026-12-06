package chipyard

import org.chipsalliance.cde.config._
import freechips.rocketchip.subsystem._
import freechips.rocketchip.rocket._

// All configs share one D$ geometry: 32 sets * 8 ways * 64 bytes = 16 KiB,
// the same capacity as LargeL1Config but 8-way, matching the training traces.
// LargeL1Config still supplies the instruction cache configuration.
class WithReg8WayDCache extends Config((site, here, up) => {
  case TilesLocated(InSubsystem) => up(TilesLocated(InSubsystem), site) map {
    case tile: RocketTileAttachParams =>
      tile.copy(tileParams = tile.tileParams.copy(
        dcache = tile.tileParams.dcache.map { cache =>
          cache.copy(nWays = 8, nSets = 32)
        }))
    case other => other
  }
})

class Reg8WayBaseConfig extends Config(
  new WithReg8WayDCache ++
  new LargeL1Config)

// Baselines
class Lru8WayConfig extends Config(
  new WithDCachePolicyExact("lru") ++ 
  new Reg8WayBaseConfig)

class ExactLru8WayConfig extends Config(
  new WithDCachePolicyExact("lru-exact") ++ 
  new Reg8WayBaseConfig)

class Random8WayConfig extends Config(
  new WithDCachePolicyExact("random") ++ 
  new Reg8WayBaseConfig)


// Linear, cross-workload (5 features), raw weights, evicts highest score
class LinRegMixedInt8Config extends Config(
  new WithDCachePolicyExact("linregmixed-int8") ++
  new Reg8WayBaseConfig)

class LinRegMixedFp32Config extends Config(
  new WithDCachePolicyExact("linregmixed-fp32") ++
  new Reg8WayBaseConfig)


// Linear, mcf only (frequency), raw weights, evicts highest score
class LinRegMcfInt8Config extends Config(
  new WithDCachePolicyExact("linregmcf-int8") ++
  new Reg8WayBaseConfig)

class LinRegMcfFp32Config extends Config(
  new WithDCachePolicyExact("linregmcf-fp32") ++
  new Reg8WayBaseConfig)


// Degree-2 polynomial, cross-workload, raw weights, evicts highest score
class PolyMixedInt8Config extends Config(
  new WithDCachePolicyExact("polymixed-int8") ++
  new Reg8WayBaseConfig)

class PolyMixedFp32Config extends Config(
  new WithDCachePolicyExact("polymixed-fp32") ++
  new Reg8WayBaseConfig)


// Degree-2 polynomial, mcf only, raw weights, evicts highest score
class PolyMcfInt8Config extends Config(
  new WithDCachePolicyExact("polymcf-int8") ++
  new Reg8WayBaseConfig)

class PolyMcfFp32Config extends Config(
  new WithDCachePolicyExact("polymcf-fp32") ++
  new Reg8WayBaseConfig)


// Per-set ranking loss, linear, raw weights, evicts highest score
class RankLinInt8Config extends Config(
  new WithDCachePolicyExact("ranklin-int8") ++
  new Reg8WayBaseConfig)

class RankLinFp32Config extends Config(
  new WithDCachePolicyExact("ranklin-fp32") ++
  new Reg8WayBaseConfig)


// Per-set ranking loss, degree-2 polynomial, raw weights, evicts highest score
class RankPolyInt8Config extends Config(
  new WithDCachePolicyExact("rankpoly-int8") ++
  new Reg8WayBaseConfig)

class RankPolyFp32Config extends Config(
  new WithDCachePolicyExact("rankpoly-fp32") ++
  new Reg8WayBaseConfig)


// Linear, DPC-3 trained per Chipyard test group, raw weights, evicts highest score
// dpc3stream: vvadd, memcpy, mm, multiply  (bwaves, milc, lbm, GemsFDTD)
class Dpc3StreamInt8Config extends Config(
  new WithDCachePolicyExact("dpc3stream-int8") ++
  new Reg8WayBaseConfig)

class Dpc3StreamFp32Config extends Config(
  new WithDCachePolicyExact("dpc3stream-fp32") ++
  new Reg8WayBaseConfig)

// dpc3irreg: spmv  (mcf, gobmk, soplex)
class Dpc3IrregInt8Config extends Config(
  new WithDCachePolicyExact("dpc3irreg-int8") ++
  new Reg8WayBaseConfig)

class Dpc3IrregFp32Config extends Config(
  new WithDCachePolicyExact("dpc3irreg-fp32") ++
  new Reg8WayBaseConfig)

// dpc3branch: qsort, rsort  (gcc, perlbench, gobmk, soplex)
class Dpc3BranchInt8Config extends Config(
  new WithDCachePolicyExact("dpc3branch-int8") ++
  new Reg8WayBaseConfig)

class Dpc3BranchFp32Config extends Config(
  new WithDCachePolicyExact("dpc3branch-fp32") ++
  new Reg8WayBaseConfig)


// Linear, L1D-matched DPC-3 training (32 x 8, hardware-exact features), evicts highest score
// l1dstream: vvadd, memcpy, mm, multiply
class L1dStreamInt8Config extends Config(
  new WithDCachePolicyExact("l1dstream-int8") ++
  new Reg8WayBaseConfig)

class L1dStreamFp32Config extends Config(
  new WithDCachePolicyExact("l1dstream-fp32") ++
  new Reg8WayBaseConfig)

// l1dirreg: spmv
class L1dIrregInt8Config extends Config(
  new WithDCachePolicyExact("l1dirreg-int8") ++
  new Reg8WayBaseConfig)

class L1dIrregFp32Config extends Config(
  new WithDCachePolicyExact("l1dirreg-fp32") ++
  new Reg8WayBaseConfig)

// l1dbranch: qsort, rsort
class L1dBranchInt8Config extends Config(
  new WithDCachePolicyExact("l1dbranch-int8") ++
  new Reg8WayBaseConfig)

class L1dBranchFp32Config extends Config(
  new WithDCachePolicyExact("l1dbranch-fp32") ++
  new Reg8WayBaseConfig)

// ---------------------------------------------------------------------------
// Sampler set dueling: true LRU vs dpc3branch-int8. All real sets follow the
// policy whose shadow copies miss less (3-bit PSEL). N1 = 1 shadow set per
// policy (set 0), N2 = 2 (sets 0 and 16). See RegDuel.scala.
class DuelBranchInt8N1Config extends Config(
  new WithDCachePolicyExact("duel1-dpc3branch-int8") ++
  new Reg8WayBaseConfig)

class DuelBranchInt8N2Config extends Config(
  new WithDCachePolicyExact("duel2-dpc3branch-int8") ++
  new Reg8WayBaseConfig)
