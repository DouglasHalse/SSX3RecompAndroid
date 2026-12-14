/* Minimal stand-in for the toolkit header src/perf.c includes on non-Windows
 * hosts, so the benchmark builds from a checkout without the submodule. */
#ifndef SSX3_BENCH_POSIX_WIN32_COMPAT_H
#define SSX3_BENCH_POSIX_WIN32_COMPAT_H
#include <stdint.h>
uint32_t xbox_TickCountMs(void);
#endif
