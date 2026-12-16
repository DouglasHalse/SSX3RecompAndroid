/* Per-frame [PERF] accounting (src/perf.c ssx3_PerfFlip), called at every
 * presented frame from vkr_backend.c. Its cost per flip is added to every
 * frame, so it must stay negligible while events, hitches and slow stretches
 * are measured. */
#include "bench.h"

extern void ssx3_PerfFlip(void);

#define PERF_FLIPS 2000000u

int bench_perf_flip(const char *work_dir)
{
    double t0, ms;
    unsigned i;

    (void)work_dir;
    t0 = bench_now_ms();
    for (i = 0; i < PERF_FLIPS; i++)
        ssx3_PerfFlip();
    ms = bench_now_ms() - t0;
    bench_report("perf_flip", ms, "flips=%u ns_per_flip=%.1f",
                 PERF_FLIPS, ms * 1e6 / (double)PERF_FLIPS);
    return 0;
}
