#include "cache_logger.h"

#include <cstdlib>
#include <stdexcept>

void cache_logger::prefetcher_initialize()
{
  const char* path = std::getenv("CACHE_LOG_PATH");
  out.open(path && *path ? path : "cache_accesses.csv");
  if (!out)
    throw std::runtime_error("cache_logger: cannot open log file");
  out << "event_id,line_addr,pc,access_type,hit\n";
}

uint32_t cache_logger::prefetcher_cache_operate(champsim::address addr, champsim::address ip, uint8_t cache_hit, bool, access_type type,
                                              uint32_t metadata_in)
{
  // line_addr is the 64-byte cache line number
  out << event_id++ << ',' << champsim::block_number{addr}.to<std::uint64_t>() << ',' << ip.to<std::uint64_t>() << ','
      << access_type_names.at(champsim::to_underlying(type)) << ',' << static_cast<unsigned>(cache_hit) << '\n';
  return metadata_in;
}

uint32_t cache_logger::prefetcher_cache_fill(champsim::address, long, long, uint8_t, champsim::address, uint32_t metadata_in) { return metadata_in; }

void cache_logger::prefetcher_final_stats() { out.flush(); }
