/* PolyBench jacobi-2d, integer build (see pb_int.h). */
#ifndef PB_JACOBI_N
#define PB_JACOBI_N 90          /* 2 arrays x 90 x 90 x 4 B = 63 KiB */
#endif
#ifndef PB_JACOBI_TSTEPS
#define PB_JACOBI_TSTEPS 10
#endif
#define N PB_JACOBI_N
#define TSTEPS PB_JACOBI_TSTEPS
#define PB_KERNEL_HEADER "jacobi-2d.h"
#define PB_NAME "jacobi2d"
#include "pb_int.h"

#define main pb_jacobi_2d_main
#include "jacobi-2d.c"
