/*
 * Performance in the session log (docs/LOGGING.md C2), [PERF]:
 *   - per event (in game, from the event start until it is left): average
 *     FPS, 1% low, worst frame -- INFO when the event is left;
 *   - a frame over 100 ms in game: WARN with where it happened (at most one
 *     line a second; the rest counted into the next);
 *   - a stretch of seconds under 50 FPS in an event (RECOMP_PERF_SLOW_FPS):
 *     WARN when it ends, with when, how slow and where the rider was;
 *   - once a minute: the last minute at DEBUG.
 * Fed by the renderer at every presented frame (ssx3_PerfFlip, vkr_backend.c
 * be_flip); the state thread (game_state.c) asks for the event's numbers
 * (ssx3_PerfEvent), handled at the next frame on the renderer's thread.
 */
#include "log.h"
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include "platform/win32_compat.h"
#include <dirent.h>
#include <time.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

extern uint32_t xbox_TickCountMs(void);
extern void ssx3_WhereNow(char *out, size_t n);       /* game_state.c */
extern const char *ssx3_ScreenNow(void);              /* ssx3_overrides.c */
extern int ssx3_InGameNow(void);                      /* game_state.c */

#define BUCKETS 1000                    /* 0.25 ms each: up to 250 ms */
#define HITCH_MS_DEFAULT 100.0
static double s_hitch_ms = -1;          /* RECOMP_PERF_HITCH_MS: a frame this long is a hitch line */
#define SETTLE_MS 2000.0                /* an event's first frames still load */

/* ---- where a span's time went -------------------------------------------
 * Every presented frame adds two numbers to its spans: the flip thread's
 * wait on the frame's GPU fence (g_vkr_wait_ms, vkr.c: the GPU work of the
 * previous frame) and the process's CPU time since the last frame. A span's
 * start also takes the threads' CPU times from /proc/self/task, so its
 * report names the threads that used most of the CPU. In the event's [PERF]
 * line and the slow-stretch WARN this is what separates an issue report's
 * cases: waiting on the GPU (GPU wait near the frame time), or on the CPU
 * (cores at or above 1, one thread taking most of it). Software rasteriser:
 * no fence wait, and the CPU figure is the renderer. Windows has the CPU
 * figures but no thread list. */
extern double g_vkr_wait_ms;            /* vkr.c */

typedef struct {
    unsigned long tid;
    char name[16];
    double ms;
    char state;                         /* R S D ... at the read */
} ThrCpu;

#define BUDGET_THREADS 48

typedef struct {
    unsigned frames;
    double ms;                          /* frame time, summed */
    double gpu_ms;                      /* fence waits, summed */
    double cpu_ms;                      /* process CPU, summed */
    double cpu_last;                    /* process CPU at the previous frame */
    ThrCpu start[BUDGET_THREADS];       /* threads at the span's start */
    int nstart;
} Budget;

static double proc_cpu_ms(void)
{
#ifdef _WIN32
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        return 0.0;
    return (double)(((unsigned long long)k.dwHighDateTime << 32 | k.dwLowDateTime)
                  + ((unsigned long long)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 1e4;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0)
        return 0.0;
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
#endif
}

#ifndef _WIN32
/* Every task's user+system CPU time (10 ms ticks on Android and Linux); the
 * process's main thread (tid == pid) is named "main". */
static int thr_cpu_list(ThrCpu *out, int max)
{
    DIR *d = opendir("/proc/self/task");
    struct dirent *de;
    long hz = sysconf(_SC_CLK_TCK);
    int n = 0;
    if (!d || hz <= 0) {
        if (d)
            closedir(d);
        return 0;
    }
    while ((de = readdir(d)) && n < max) {
        char path[64], line[512], *rp;
        unsigned long tid = (unsigned long)atol(de->d_name), ut = 0, st = 0;
        FILE *f;
        if (!tid)
            continue;
        snprintf(path, sizeof path, "/proc/self/task/%lu/stat", tid);
        if (!(f = fopen(path, "r")))
            continue;
        if (!fgets(line, sizeof line, f)) {
            fclose(f);
            continue;
        }
        fclose(f);
        rp = strrchr(line, ')');
        if (!rp || sscanf(rp + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu",
                          &ut, &st) != 2)
            continue;
        out[n].tid = tid;
        out[n].ms = (double)(ut + st) * 1000.0 / (double)hz;
        out[n].state = rp[2];
        out[n].name[0] = 0;
        if ((long)tid == (long)getpid())
            strcpy(out[n].name, "main");
        else {
            snprintf(path, sizeof path, "/proc/self/task/%lu/comm", tid);
            if ((f = fopen(path, "r"))) {
                if (fgets(out[n].name, sizeof out[n].name, f)) {
                    size_t l = strlen(out[n].name);
                    while (l && (out[n].name[l - 1] == '\n' || out[n].name[l - 1] == '\r'))
                        out[n].name[--l] = 0;
                }
                fclose(f);
            }
        }
        n++;
    }
    closedir(d);
    return n;
}

/* RECOMP_HITCH_PROBE=1: every flip snapshots the threads' CPU times, and a
 * hitch line adds what the CPU did during that frame: each thread's CPU time
 * since the previous flip, the largest first, with its /proc state letter.
 * GPU wait alone cannot tell a frame that was busy (and in which thread)
 * from one that was blocked.
 * =2 also runs a sampler thread: while a frame is open past 60 ms it reads
 * every thread's wait channel (/proc/self/task/<tid>/wchan) every 5 ms, and
 * the hitch line lists where the threads spent the wait. */
#include <pthread.h>
#include <sys/syscall.h>

static double now_ms(void);

static ThrCpu s_hp_prev[BUDGET_THREADS], s_hp_cur[BUDGET_THREADS];
static double s_hp_d[BUDGET_THREADS];   /* each thread's CPU in the frame that ended */
static int s_hp_nprev, s_hp_ncur, s_hp_on = -1;
static double s_hp_framecpu;            /* the same, summed */
static unsigned s_hp_upd, s_hp_upd_prev; /* game updates (60 Hz steps) per frame */
static double s_hp_lastflip;            /* now_ms() of the last flip */
static unsigned long s_hp_flip_tid;     /* the thread that flips (the frame's own) */

static int hitch_probe_on(void)
{
    if (s_hp_on < 0) {
        const char *e = getenv("RECOMP_HITCH_PROBE");
        s_hp_on = e && *e && *e != '0' ? atoi(e) : 0;
        if (e && *e && *e != '0' && s_hp_on < 1)
            s_hp_on = 1;
    }
    return s_hp_on;
}

typedef struct {
    unsigned long tid;
    char name[12];
    char wchan[28];
    unsigned n;
} HpWait;

static pthread_mutex_t s_hp_lock = PTHREAD_MUTEX_INITIALIZER;
static HpWait s_hp_wait[48], s_hp_done[48];   /* collecting / the last frame's */
static int s_hp_nwait, s_hp_ndone;

static void hp_read_wchan(unsigned long tid, char *out, size_t n)
{
    char path[64];
    FILE *f;
    size_t l;

    snprintf(path, sizeof path, "/proc/self/task/%lu/wchan", tid);
    if (!(f = fopen(path, "r"))) {
        snprintf(out, n, "?");
        return;
    }
    if (!fgets(out, (int)n, f))
        out[0] = 0;
    fclose(f);
    for (l = strlen(out); l && (out[l - 1] == '\n' || out[l - 1] == '\r'); l--)
        out[l - 1] = 0;
    if (!out[0])
        snprintf(out, n, "0");
}

static void *hp_sampler(void *unused)
{
    (void)unused;
    for (;;) {
        struct timespec ts = { 0, 5 * 1000 * 1000 };
        ThrCpu cur[BUDGET_THREADS];
        double lf;
        int nn, i, k;

        nanosleep(&ts, NULL);
        lf = s_hp_lastflip;
        if (!lf || now_ms() - lf < 60.0)
            continue;
        nn = thr_cpu_list(cur, BUDGET_THREADS);
        pthread_mutex_lock(&s_hp_lock);
        for (i = 0; i < nn; i++) {
            char wc[28];
            hp_read_wchan(cur[i].tid, wc, sizeof wc);
            for (k = 0; k < s_hp_nwait; k++)
                if (s_hp_wait[k].tid == cur[i].tid && !strcmp(s_hp_wait[k].wchan, wc)) {
                    s_hp_wait[k].n++;
                    break;
                }
            if (k == s_hp_nwait && s_hp_nwait < (int)(sizeof s_hp_wait / sizeof s_hp_wait[0])) {
                s_hp_wait[k].tid = cur[i].tid;
                snprintf(s_hp_wait[k].name, sizeof s_hp_wait[k].name, "%s",
                         cur[i].name[0] ? cur[i].name : "?");
                snprintf(s_hp_wait[k].wchan, sizeof s_hp_wait[k].wchan, "%s", wc);
                s_hp_wait[k].n = 1;
                s_hp_nwait++;
            }
        }
        pthread_mutex_unlock(&s_hp_lock);
    }
    return NULL;
}

static void hitch_probe_snap(void)
{
    static int started;
    s_hp_lastflip = now_ms();
    if (hitch_probe_on() >= 2) {
        /* the samples of the frame that just ended, for say() */
        pthread_mutex_lock(&s_hp_lock);
        memcpy(s_hp_done, s_hp_wait, sizeof s_hp_done);
        s_hp_ndone = s_hp_nwait;
        s_hp_nwait = 0;
        memset(s_hp_wait, 0, sizeof s_hp_wait);
        pthread_mutex_unlock(&s_hp_lock);
    }
#ifdef SYS_gettid
    s_hp_flip_tid = (unsigned long)syscall(SYS_gettid);
#endif
    if (!hitch_probe_on())
        return;
    if (hitch_probe_on() >= 2 && !started) {
        pthread_t th;
        started = 1;
        if (pthread_create(&th, NULL, hp_sampler, NULL) == 0)
            pthread_detach(th);
    }
    /* the frame that just ended: each thread's CPU since the previous flip */
    {
        ThrCpu now[BUDGET_THREADS];
        extern unsigned ssx3_UpdateCount(void);
        unsigned u = ssx3_UpdateCount();
        s_hp_upd = u - s_hp_upd_prev;
        s_hp_upd_prev = u;
        int nn = thr_cpu_list(now, BUDGET_THREADS), i, k;
        double tot = 0.0;
        for (i = 0; i < nn; i++) {
            double d = 0.0;
            for (k = 0; k < s_hp_nprev; k++)
                if (s_hp_prev[k].tid == now[i].tid) {
                    d = now[i].ms - s_hp_prev[k].ms;
                    break;
                }
            if (d < 0.0 || !s_hp_nprev)
                d = 0.0;
            s_hp_cur[i] = now[i];
            s_hp_d[i] = d;
            tot += d;
        }
        s_hp_ncur = nn;
        s_hp_framecpu = tot;
        memcpy(s_hp_prev, now, sizeof now);
        s_hp_nprev = nn;
    }
}

/* "; CPU 41 ms, Thread-2(25136) 10S; wait: exec(25140) 30xhrtimer_nanosleep; Thread-2(25136) 26xfutex_wait_queue_me" */
static void hitch_probe_say(char *out, size_t n)
{
    double d[BUDGET_THREADS];
    int nn, i, k, c, l;
    unsigned long top[2] = { 0, 0 };
    int ntop = 0;

    if (n)
        out[0] = 0;
    if (!hitch_probe_on() || !s_hp_ncur || !n)
        return;
    nn = s_hp_ncur;
    memcpy(d, s_hp_d, sizeof(double) * (size_t)nn);
    l = snprintf(out, n, "; %u upd, CPU %.0f ms", s_hp_upd, s_hp_framecpu);
    for (c = 0; c < 5; c++) {
        int best = -1;
        for (i = 0; i < nn; i++)
            if (d[i] > 0.0 && (best < 0 || d[i] > d[best]))
                best = i;
        if (best < 0 || l >= (int)n)
            break;
        if (ntop < 2 && s_hp_cur[best].tid != s_hp_flip_tid)
            top[ntop++] = s_hp_cur[best].tid;
        l += snprintf(out + l, n - l, ", %s(%lu) %.0f%c",
                      s_hp_cur[best].name[0] ? s_hp_cur[best].name : "?", s_hp_cur[best].tid,
                      d[best], s_hp_cur[best].state);
        d[best] = 0.0;
    }
    if (hitch_probe_on() >= 2) {
        unsigned long wtids[3];
        int nw = 0;
        wtids[nw++] = s_hp_flip_tid;
        for (i = 0; i < ntop; i++)
            if (top[i] && top[i] != s_hp_flip_tid)
                wtids[nw++] = top[i];
        pthread_mutex_lock(&s_hp_lock);
        for (i = 0; i < nw && l < (int)n; i++) {
            int shown = 0;
            for (c = 0; c < 4 && l < (int)n; c++) {
                int best = -1;
                for (k = 0; k < s_hp_ndone; k++)
                    if (s_hp_done[k].tid == wtids[i] && s_hp_done[k].n &&
                        (best < 0 || s_hp_done[k].n > s_hp_done[best].n))
                        best = k;
                if (best < 0)
                    break;
                l += snprintf(out + l, n - l, "%s %s(%lu) %ux%s",
                              shown ? "," : (i ? ";" : "; wait:"),
                              s_hp_done[best].name, s_hp_done[best].tid, s_hp_done[best].n,
                              s_hp_done[best].wchan);
                s_hp_done[best].n = 0;
                shown = 1;
            }
        }
        pthread_mutex_unlock(&s_hp_lock);
    }
}
#else
static int hitch_probe_on(void) { return 0; }
static void hitch_probe_snap(void) { }
static void hitch_probe_say(char *out, size_t n) { if (n) out[0] = 0; }
#endif

static void budget_begin(Budget *b)
{
    memset(b, 0, sizeof *b);
#ifndef _WIN32
    b->nstart = thr_cpu_list(b->start, BUDGET_THREADS);
#endif
    b->cpu_last = proc_cpu_ms();
}

/* one presented frame */
static void budget_tick(Budget *b, double dt)
{
    double c = proc_cpu_ms();
    b->frames++;
    b->ms += dt;
    if (c > b->cpu_last)
        b->cpu_ms += c - b->cpu_last;
    b->cpu_last = c;
    if (g_vkr_wait_ms > 0.0)
        b->gpu_ms += g_vkr_wait_ms;
}

/* "; 43.0 ms/frame: GPU wait 31.0 ms, CPU 24.4 ms/frame (0.57 cores: main 30%, exec 19%, flip 4%)"
 * (with_names 0 leaves the threads out); empty when the span has no frames */
static void budget_say(const Budget *b, int with_names, char *out, size_t n)
{
    size_t l;
    if (n)
        out[0] = 0;
    if (!b->frames || b->ms <= 0.0 || !n)
        return;
    l = (size_t)snprintf(out, n, "%.1f ms/frame: GPU wait %.1f ms, CPU %.1f ms/frame (%.2f cores",
                         b->ms / b->frames, b->gpu_ms / b->frames, b->cpu_ms / b->frames,
                         b->cpu_ms / b->ms);
    if (l >= n)
        l = n - 1;
#ifndef _WIN32
    if (with_names) {
        ThrCpu now[BUDGET_THREADS];
        double d[BUDGET_THREADS], tot = 0.0;
        int nn = thr_cpu_list(now, BUDGET_THREADS), i, k, c;
        for (i = 0; i < nn; i++) {
            d[i] = now[i].ms;
            for (k = 0; k < b->nstart; k++)
                if (b->start[k].tid == now[i].tid) {
                    d[i] = now[i].ms - b->start[k].ms;
                    break;
                }
            if (d[i] < 0.0)
                d[i] = 0.0;
            tot += d[i];
        }
        for (c = 0; c < 3 && tot > 0.0; c++) {
            int best = -1, w;
            for (i = 0; i < nn; i++)
                if (d[i] > 0.0 && (best < 0 || d[i] > d[best]))
                    best = i;
            if (best < 0)
                break;
            w = snprintf(out + l, n - l, "%s %s %.0f%%", c ? "," : ":",
                         now[best].name[0] ? now[best].name : "?", 100.0 * d[best] / tot);
            if (w > 0 && l + (size_t)w < n)
                l += (size_t)w;
            else {
                l = n - 1;
                break;
            }
            d[best] = 0.0;
        }
    }
#else
    (void)with_names;
#endif
    if (l < n)
        snprintf(out + l, n - l, ")");
}

typedef struct {
    unsigned frames, hist[BUCKETS + 1];
    double total_ms, worst_ms;
    Budget b;
} Span;

static Span s_event, s_minute;
static char s_event_name[64];
static double s_event_t0;
static volatile int s_req_start, s_req_report;   /* handled at the next frame */
static char s_req_name[64];

/* A slow stretch: consecutive seconds in an event under RECOMP_PERF_SLOW_FPS
 * (default 50), said once it ends if it lasted SLOW_MIN_S or more -- when
 * (seconds into the event, the uptime column), how long, how slow and where
 * the rider was. Single long frames are the hitch lines instead. */
#define SLOW_MIN_S 2
typedef struct {
    int secs;                           /* 0: none running */
    unsigned frames;
    double ms, lowest_fps, t0_event, t0_up;
    float from[3], to[3];
    int have_from, have_to;
    Budget b;
} Slow;
static Slow s_slow;
static double s_slow_fps = -1;

extern int ssx3_PlayerPos(float out[3]);              /* game_state.c */
extern double log_uptime(void);

/* " at (x, y, z)" when player 1 is in a race */
static void pos_words(char *out, size_t n, int have, const float p[3])
{
    if (have)
        snprintf(out, n, " (rider at %.0f, %.0f, %.0f)", p[0], p[1], p[2]);
    else
        out[0] = 0;
}

static void slow_end(void)
{
    if (s_slow.secs >= SLOW_MIN_S && s_slow.ms > 0) {
        char from[64], to[64], bud[200], tail[220];
        pos_words(from, sizeof from, s_slow.have_from, s_slow.from);
        pos_words(to, sizeof to, s_slow.have_to, s_slow.to);
        budget_say(&s_slow.b, 1, bud, sizeof bud);
        tail[0] = 0;
        if (bud[0])
            snprintf(tail, sizeof tail, "; %s", bud);
        log_msg(LOG_WARN, "PERF", "slow for %d s in %s: %.1f FPS average, lowest second %.0f FPS; from %.0f s "
                "into the event (+%.1f)%s to %.0f s%s%s", s_slow.secs, s_event_name,
                s_slow.frames * 1000.0 / s_slow.ms, s_slow.lowest_fps, s_slow.t0_event / 1000.0,
                s_slow.t0_up, from, (s_slow.t0_event + s_slow.ms) / 1000.0, to, tail);
    }
    memset(&s_slow, 0, sizeof s_slow);
}

/* one second of an event's frames: frames over ms */
static void slow_second(unsigned frames, double ms, double t_event, double gpu_ms, double cpu_ms)
{
    double fps = frames * 1000.0 / ms;
    if (s_slow_fps < 0) {
        const char *e = getenv("RECOMP_PERF_SLOW_FPS");
        s_slow_fps = e && *e ? atof(e) : 50.0;
    }
    if (fps >= s_slow_fps) {
        if (s_slow.secs)
            slow_end();
        return;
    }
    if (!s_slow.secs) {
        s_slow.t0_event = t_event - ms;
        s_slow.t0_up = log_uptime() - ms / 1000.0;
        s_slow.lowest_fps = fps;
        s_slow.have_from = ssx3_PlayerPos(s_slow.from);
        budget_begin(&s_slow.b);
    }
    s_slow.secs++;
    s_slow.frames += frames;
    s_slow.ms += ms;
    s_slow.b.frames += frames;
    s_slow.b.ms += ms;
    s_slow.b.gpu_ms += gpu_ms;
    s_slow.b.cpu_ms += cpu_ms;
    if (fps < s_slow.lowest_fps)
        s_slow.lowest_fps = fps;
    s_slow.have_to = ssx3_PlayerPos(s_slow.to);
}

static double now_ms(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
#else
    return (double)xbox_TickCountMs();
#endif
}

static void span_add(Span *s, double dt)
{
    int b = (int)(dt * 4.0);
    s->frames++;
    s->total_ms += dt;
    if (dt > s->worst_ms)
        s->worst_ms = dt;
    s->hist[b < 0 ? 0 : b > BUCKETS ? BUCKETS : b]++;
}

/* the frame time 99% of the frames stay under */
static double span_p99(const Span *s)
{
    unsigned want = s->frames - s->frames / 100, have = 0;
    int b;
    for (b = 0; b <= BUCKETS; b++)
        if ((have += s->hist[b]) >= want)
            return b < BUCKETS ? (b + 1) / 4.0 : s->worst_ms;
    return s->worst_ms;
}

static void span_say(int level, const char *what, const Span *s)
{
    char bud[200], tail[220];
    if (!s->frames || s->total_ms <= 0)
        return;
    budget_say(&s->b, 1, bud, sizeof bud);
    tail[0] = 0;
    if (bud[0])
        snprintf(tail, sizeof tail, "; %s", bud);
    log_msg(level, "PERF", "%s: %.1f FPS average, 1%% low %.1f FPS, worst frame %.0f ms (%u frames, %.0f s)%s",
            what, s->frames * 1000.0 / s->total_ms, 1000.0 / span_p99(s), s->worst_ms, s->frames,
            s->total_ms / 1000.0, tail);
}

static volatile float s_fps_last;       /* frames in the last whole second */

float ssx3_PerfLastFps(void)
{
    return s_fps_last;
}

/* "132 s into Gravitude", or "" outside an event */
void ssx3_PerfEventTime(char *out, size_t n)
{
    if (s_event_name[0] && s_event_t0 > 0)
        snprintf(out, n, "%.0f s into %s", (now_ms() - s_event_t0) / 1000.0, s_event_name);
    else if (n)
        out[0] = 0;
}

void ssx3_PerfEvent(const char *name)
{
    if (name) {
        snprintf(s_req_name, sizeof s_req_name, "%s", name);
        s_req_start = 1;
    } else {
        s_req_report = 1;
    }
}

void ssx3_PerfFlip(void)
{
    static double last, minute_t, hitch_t;
    static unsigned sec_frames;
    static double sec_t0, sec_cpu0, sec_gpu;
    static int begun;
    static unsigned hitches_unsaid;
    double t = now_ms(), dt = last ? t - last : 0;
    last = t;
    hitch_probe_snap();
    if (s_req_report || s_req_start) {
        slow_end();
        sec_frames = 0;
        sec_t0 = t;
        if (s_req_report) {
            s_req_report = 0;
            if (s_event_name[0])
                span_say(LOG_INFO, s_event_name, &s_event);
            memset(&s_event, 0, sizeof s_event);
            s_event_name[0] = 0;
        }
        if (s_req_start) {
            s_req_start = 0;
            memset(&s_event, 0, sizeof s_event);
            snprintf(s_event_name, sizeof s_event_name, "%s", s_req_name);
            s_event_t0 = t;
            budget_begin(&s_event.b);
        }
        return;                         /* the frame across the change does not count */
    }
    if (dt <= 0)
        return;
    {
        static unsigned frames;
        static double t0;
        if (!t0)
            t0 = t;
        frames++;
        if (t - t0 >= 1000.0) {
            s_fps_last = (float)(frames * 1000.0 / (t - t0));
            frames = 0;
            t0 = t;
        }
    }
    if (!begun) {
        begun = 1;
        budget_begin(&s_minute.b);
    }
    span_add(&s_minute, dt);
    budget_tick(&s_minute.b, dt);
    if (s_event_name[0] && t - s_event_t0 < SETTLE_MS)
        return;
    if (s_event_name[0]) {
        span_add(&s_event, dt);
        budget_tick(&s_event.b, dt);
        if (!sec_frames) {
            sec_t0 = t - dt;
            sec_cpu0 = proc_cpu_ms();
            sec_gpu = 0.0;
        }
        if (g_vkr_wait_ms > 0.0)
            sec_gpu += g_vkr_wait_ms;
        sec_frames++;
        if (t - sec_t0 >= 1000.0) {
            double c1 = proc_cpu_ms();
            slow_second(sec_frames, t - sec_t0, t - s_event_t0, sec_gpu,
                        c1 > sec_cpu0 ? c1 - sec_cpu0 : 0.0);
            sec_frames = 0;
        }
    }
    if (s_hitch_ms < 0) {
        const char *e = getenv("RECOMP_PERF_HITCH_MS");
        s_hitch_ms = e && atof(e) >= 20.0 ? atof(e) : HITCH_MS_DEFAULT;
    }
    if (dt >= s_hitch_ms && ssx3_InGameNow()) {
        if (t - hitch_t >= 1000.0) {
            char where[256];
            const char *scr = ssx3_ScreenNow();
            float pos[3];
            ssx3_WhereNow(where, sizeof where);
            if (strcmp(scr, "in game"))
                snprintf(where + strlen(where), sizeof where - strlen(where), ", %s", scr);
            if (s_event_name[0])
                snprintf(where + strlen(where), sizeof where - strlen(where), ", %.0f s into the event",
                         (t - s_event_t0) / 1000.0);
            if (ssx3_PlayerPos(pos))
                snprintf(where + strlen(where), sizeof where - strlen(where), ", rider at %.0f, %.0f, %.0f",
                         pos[0], pos[1], pos[2]);
            {
                extern double g_vkr_wait_ms;
                extern unsigned g_vkr_tex_made;
                static unsigned tex_seen;
                char hp[480];

                hitch_probe_say(hp, sizeof hp);
                /* GPU wait is the flip's fence: what the frame spent rendering.
                 * The rest is the guest thread (streaming, loading) or the
                 * host making textures. */
                if (hitches_unsaid)
                    log_msg(LOG_WARN, "PERF", "frame took %.0f ms (%s); %u more since the last such line; "
                            "GPU wait %.0f ms, %u textures made (%u new)%s",
                            dt, where, hitches_unsaid, g_vkr_wait_ms, g_vkr_tex_made,
                            g_vkr_tex_made - tex_seen, hp);
                else
                    log_msg(LOG_WARN, "PERF", "frame took %.0f ms (%s); GPU wait %.0f ms, "
                            "%u textures made (%u new)%s", dt, where, g_vkr_wait_ms, g_vkr_tex_made,
                            g_vkr_tex_made - tex_seen, hp);
                tex_seen = g_vkr_tex_made;
            }
            hitch_t = t;
            hitches_unsaid = 0;
        } else {
            hitches_unsaid++;
        }
    }
    if (!minute_t)
        minute_t = t;
    if (t - minute_t >= 60000.0) {
        span_say(LOG_DEBUG, "last minute", &s_minute);
        memset(&s_minute, 0, sizeof s_minute);
        budget_begin(&s_minute.b);
        minute_t = t;
    }
}

/* the session ends (journal_session_end) in an event: its numbers so far */
void ssx3_PerfSessionEnd(void)
{
    slow_end();
    if (s_event_name[0] && s_event.frames) {
        char what[96];
        snprintf(what, sizeof what, "%s (until the session ended)", s_event_name);
        span_say(LOG_INFO, what, &s_event);
    }
}
