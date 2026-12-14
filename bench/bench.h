/* Host-side performance benchmarks: common bits (bench/).
 *
 * Each benchmark runs production code from this tree on synthetic inputs and
 * prints one JSON line (BENCH_RESULT ...) with wall-clock time and the peak
 * working set of the process. bench/run.py builds this executable, runs each
 * workload in its own process several times and aggregates the numbers.
 */
#ifndef SSX3_BENCH_H
#define SSX3_BENCH_H

#include <stdint.h>
#include <stddef.h>

double bench_now_ms(void);
unsigned long long bench_peak_kb(void);

/* Formats the detail string, reads the peak working set and prints
 *   BENCH_RESULT {"bench":"...","wall_ms":...,"peak_kb":...,"detail":"..."}
 * The detail string must not contain quotes or control characters. */
void bench_report(const char *name, double wall_ms, const char *fmt, ...);

/* Prints an error and returns 1 (the workload's exit status). */
int bench_error(const char *name, const char *fmt, ...);

/* Input names: bench/run.py generates these inside the work directory. */
#define BENCH_XISO_IMAGE  "xiso_large.iso"
#define BENCH_XISO_OUT    "xiso_out"
#define BENCH_XISO_MARKER "data/bench_marker.bin"
#define BENCH_HDTEX_DIR   "hdtex_pack"
#define BENCH_HDTEX_MAP   "ssx3_map.txt"

int bench_xiso_probe(const char *work_dir);
int bench_xiso_extract(const char *work_dir);
int bench_hdtex_hash(const char *work_dir);
int bench_hdtex_preload(const char *work_dir);
int bench_ui_text(const char *work_dir);
int bench_perf_flip(const char *work_dir);

#endif
