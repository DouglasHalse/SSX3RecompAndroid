#define _GNU_SOURCE 1
#include "thread_tune.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ANDROID__)
# include <errno.h>
# include <sched.h>
# include <sys/prctl.h>
# include <sys/resource.h>
# include <unistd.h>

/* cpufreq is the only topology a phone app can read without root: the fastest
 * cluster is the set of CPUs whose maximum frequency matches the highest one.
 * Read once per call; the files never change while the app runs. */
static unsigned long cpu_max_khz(int cpu)
{
    char path[96];
    unsigned long khz = 0;
    FILE *f;

    snprintf(path, sizeof path,
             "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
    if ((f = fopen(path, "r")) != NULL) {
        if (fscanf(f, "%lu", &khz) != 1)
            khz = 0;
        fclose(f);
    }
    return khz;
}

static int fast_cpus(cpu_set_t *set)
{
    unsigned long khz[16], best = 0;
    int i, n = 0;

    for (i = 0; i < 16; i++) {
        khz[i] = cpu_max_khz(i);
        if (khz[i] > best)
            best = khz[i];
    }
    if (best == 0)
        return 0;
    CPU_ZERO(set);
    for (i = 0; i < 16; i++)
        if (khz[i] && khz[i] * 10 >= best * 9) {
            CPU_SET(i, set);
            n++;
        }
    return n;
}
#endif

void ssx3_TuneThread(const char *role, int pin)
{
#if defined(__ANDROID__)
    /* The role is the thread's name in /proc/self/task/<tid>/comm, which is
     * what the [PERF] frame budget and RECOMP_PROFILE print. */
    if (role && *role)
        prctl(PR_SET_NAME, role, 0, 0, 0);
    /* RLIMIT_NICE is normally 0 for an app, so a negative nice is refused and
     * the thread keeps its own. Say it once instead of pretending it worked. */
    if (setpriority(PRIO_PROCESS, 0, -10) != 0)
        fprintf(stderr, "[TUNE] %s: nice -10 refused (%s)\n", role, strerror(errno));
    if (pin) {
        const char *e = getenv("RECOMP_TUNE");
        cpu_set_t set;
        int n;

        if (!e || !*e || *e == '0')
            return;
        n = fast_cpus(&set);
        if (n && sched_setaffinity(0, sizeof set, &set) == 0)
            fprintf(stderr, "[TUNE] %s: pinned to %d fast CPU(s)\n", role, n);
        else
            fprintf(stderr, "[TUNE] %s: affinity unchanged\n", role);
    }
#else
    (void)role;
    (void)pin;
#endif
}
