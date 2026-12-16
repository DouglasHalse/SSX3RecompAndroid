/* Entry point of the host benchmark executable:
 *   bench_suite <workload> [work-dir]      run one workload, print BENCH_RESULT
 *   bench_suite --list                     print the workload names
 * bench/run.py is the supported way to run it.
 */
#include "bench.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    int (*run)(const char *work_dir);
} Bench;

static const Bench k_benches[] = {
    {"xiso_probe", bench_xiso_probe},
    {"xiso_extract", bench_xiso_extract},
    {"hdtex_hash", bench_hdtex_hash},
    {"hdtex_preload", bench_hdtex_preload},
    {"ui_text", bench_ui_text},
    {"perf_flip", bench_perf_flip},
};

int main(int argc, char **argv)
{
    size_t i;
    const char *work;

    if (argc >= 2 && !strcmp(argv[1], "--list")) {
        for (i = 0; i < sizeof k_benches / sizeof k_benches[0]; i++)
            printf("%s\n", k_benches[i].name);
        return 0;
    }
    if (argc < 2) {
        fprintf(stderr, "usage: %s <workload|--list> [work-dir]\n", argv[0]);
        return 2;
    }
    work = argc > 2 ? argv[2] : ".";
    for (i = 0; i < sizeof k_benches / sizeof k_benches[0]; i++) {
        if (!strcmp(argv[1], k_benches[i].name))
            return k_benches[i].run(work);
    }
    fprintf(stderr, "unknown workload: %s\n", argv[1]);
    return 2;
}
