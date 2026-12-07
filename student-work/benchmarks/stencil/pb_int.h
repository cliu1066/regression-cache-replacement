/* Included by each pb_<kernel>.c wrapper before the PolyBench kernel source.
 *
 * The core has no FPU, so the stencils run on unsigned 32-bit integers:
 *   - DATA_TYPE becomes uint32_t (wrap-around is defined, unlike int);
 *   - SCALAR_VAL(x) becomes the constant x * 8 truncated to an integer, so
 *     0.2 -> 1, 0.125 -> 1, 0.5 -> 4, 0.7 -> 5, 2.0 -> 16.
 * The numbers are meaningless as physics, but the loop nests, array shapes
 * and therefore the memory access pattern are exactly PolyBench's.
 *
 * The timer hooks become the course harness's BENCH_BEGIN/BENCH_END, and
 * every array PolyBench allocates is hashed when the kernel finishes.
 *
 * PB_KERNEL_HEADER is the kernel's own header; PB_NAME the phase name.
 */
#include "bench.h"
#define DATA_TYPE_IS_INT
#include <polybench.h>
#include PB_KERNEL_HEADER

#undef DATA_TYPE
#define DATA_TYPE uint32_t
#undef DATA_PRINTF_MODIFIER
#define DATA_PRINTF_MODIFIER "%u "
#undef SCALAR_VAL
#define SCALAR_VAL(x) ((DATA_TYPE)((x) * 8))

void pb_checksum_arrays(void);

#undef polybench_start_instruments
#undef polybench_stop_instruments
#define polybench_start_instruments BENCH_BEGIN();
#define polybench_stop_instruments BENCH_END(PB_NAME); pb_checksum_arrays();
