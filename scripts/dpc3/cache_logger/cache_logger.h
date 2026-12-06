#ifndef CACHE_LOGGER_H
#define CACHE_LOGGER_H

#include <cstdint>
#include <fstream>

#include "champsim.h"
#include "modules.h"

// Logs every access the attached cache's prefetcher callback receives as one CSV row
// (event_id,line_addr,pc,access_type,hit) and issues no prefetches.
// Output path: $CACHE_LOG_PATH (default cache_accesses.csv).
class cache_logger : public champsim::modules::prefetcher
{
  std::ofstream out;
  std::uint64_t event_id = 0;

public:
  using prefetcher::prefetcher;

  void prefetcher_initialize();
  uint32_t prefetcher_cache_operate(champsim::address addr, champsim::address ip, uint8_t cache_hit, bool useful_prefetch, access_type type,
                                    uint32_t metadata_in);
  uint32_t prefetcher_cache_fill(champsim::address addr, long set, long way, uint8_t prefetch, champsim::address evicted_addr, uint32_t metadata_in);
  void prefetcher_final_stats();
};

#endif
