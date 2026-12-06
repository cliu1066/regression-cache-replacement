/* PolyBench heat-3d, integer build (see pb_int.h). */
#ifndef PB_HEAT_N
#define PB_HEAT_N 24            /* 2 arrays x 24^3 x 4 B = 108 KiB */
#endif
#ifndef PB_HEAT_TSTEPS
#define PB_HEAT_TSTEPS 6
#endif
#define N PB_HEAT_N
#define TSTEPS PB_HEAT_TSTEPS
#define PB_KERNEL_HEADER "heat-3d.h"
#define PB_NAME "heat3d"
#include "pb_int.h"

#define main pb_heat_3d_main
#include "heat-3d.c"
