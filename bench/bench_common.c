/* Timing and peak-memory helpers for the host benchmarks. */
#include "bench.h"

#include <stdarg.h>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#else
#include <sys/resource.h>
#include <time.h>
#endif

double bench_now_ms(void)
{
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (!freq.QuadPart)
        QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

unsigned long long bench_peak_kb(void)
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pm;
    pm.cb = sizeof pm;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof pm))
        return 0;
    return (unsigned long long)pm.PeakWorkingSetSize / 1024u;
#else
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) != 0)
        return 0;
#ifdef __APPLE__
    return (unsigned long long)ru.ru_maxrss / 1024u;   /* bytes */
#else
    return (unsigned long long)ru.ru_maxrss;          /* KiB on Linux */
#endif
#endif
}

void bench_report(const char *name, double wall_ms, const char *fmt, ...)
{
    char detail[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    printf("BENCH_RESULT {\"bench\":\"%s\",\"wall_ms\":%.3f,\"peak_kb\":%llu,\"detail\":\"%s\"}\n",
           name, wall_ms, bench_peak_kb(), detail);
    fflush(stdout);
}

int bench_error(const char *name, const char *fmt, ...)
{
    char msg[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    fprintf(stderr, "BENCH_ERROR %s: %s\n", name, msg);
    return 1;
}
