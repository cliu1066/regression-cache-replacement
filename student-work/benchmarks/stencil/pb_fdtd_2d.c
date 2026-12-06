/* PolyBench fdtd-2d, integer build (see pb_int.h). */
#ifndef PB_FDTD_NX
#define PB_FDTD_NX 64           /* 3 arrays x 64 x 64 x 4 B = 48 KiB */
#endif
#ifndef PB_FDTD_NY
#define PB_FDTD_NY 64
#endif
#ifndef PB_FDTD_TMAX
#define PB_FDTD_TMAX 10
#endif
#define NX PB_FDTD_NX
#define NY PB_FDTD_NY
#define TMAX PB_FDTD_TMAX
#define PB_KERNEL_HEADER "fdtd-2d.h"
#define PB_NAME "fdtd2d"
#include "pb_int.h"

#define main pb_fdtd_2d_main
#include "fdtd-2d.c"
