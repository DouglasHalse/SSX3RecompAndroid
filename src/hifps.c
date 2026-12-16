/*
 * High frame rates (docs/HIGH-FPS.md): measurement and, later, frames
 * rendered between the game's 60 Hz frames.
 *
 * RECOMP_FPS_STATS=1: once a second
 *   [FPS] updates U, game frames G, presented P (new N)
 * U = in-game updates (sub_000CC8F0, the 60 Hz simulation step; must stay
 * 60 whatever the display does), G = frames the game flipped, P = window
 * presents, N = presents showing a frame not shown before.
 */
#include "log.h"
#ifdef _WIN32
#include <windows.h>
#else
#include "platform/win32_compat.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef _WIN32
extern void xbox_FramebufferCounters(long *flips, long *shown, long *loops);
#endif

static volatile LONG s_updates;
static volatile LONG s_started;

static DWORD WINAPI stats_thread(LPVOID unused)
{
    long f0 = 0, s0 = 0, l0 = 0, f, s, l;
    LONG u0 = 0, u;
    (void)unused;
#ifdef _WIN32
    xbox_FramebufferCounters(&f0, &s0, &l0);
#endif
    u0 = s_updates;
    for (;;) {
        Sleep(1000);
        f = s = l = 0;
#ifdef _WIN32
        xbox_FramebufferCounters(&f, &s, &l);
#endif
        u = s_updates;
        log_msg(LOG_INFO, "FPS", "updates %ld, game frames %ld, presented %ld (new %ld)",
                (long)(u - u0), f - f0, l - l0, s - s0);
        u0 = u; f0 = f; s0 = s; l0 = l;
    }
    return 0;
}

unsigned ssx3_UpdateCount(void)
{
    return (unsigned)s_updates;
}

/* From the in-game update wrapper (sub_000CC8F0), once per simulation step. */
void ssx3_HfUpdateTick(void)
{
    InterlockedIncrement(&s_updates);
    if (!s_started && InterlockedExchange(&s_started, 1) == 0) {
        const char *e = getenv("RECOMP_FPS_STATS");
        if (e && *e && *e != '0')
            CreateThread(NULL, 0, stats_thread, NULL, 0, NULL);
    }
}

/* ---- Draw matching between game frames (docs/HIGH-FPS.md item 4) ----
 * RECOMP_HF_MATCH=1: every vertex-program draw is noted with a key --
 * program, primitive, counts, textures and its first two vertices' inputs
 * (object space: the same mesh gives the same key frame after frame) --
 * its category and its 192 constant registers. At each flip frame N's
 * draws are paired with N-1's: the k-th draw with a key with the k-th draw
 * with that key. Once a second, [HFMATCH]: draws per frame, matched %, and
 * how many matched draws had different constants (they moved: what
 * interpolation acts on), per category. */
#define HF_MAXD 4096
typedef struct { uint64_t key; uint8_t cat; uint8_t nin; float c[192][4]; float v0[16][4]; } HfDraw;
static HfDraw *s_fr[2];
static int s_fn[2], s_cur;
static int s_match = -1;
static struct { unsigned d[3], m[3], moved[3], frames; unsigned vch[3][16]; double vd[3][16]; } s_acc;

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    while (n--) { h ^= *b++; h *= 1099511628211ull; }
    return h;
}

/* cat: 0 = 3D, 1 = 2D (w == 1), 2 = offscreen (render-to-texture). */
void ssx3_HfNoteDraw(uint32_t prog, uint32_t prim, uint32_t n, uint32_t nidx, uint32_t nin,
                     const float *in, const void *const tex[4], const float (*consts)[4], int cat)
{
    HfDraw *d;
    uint64_t k = 1469598103934665603ull;
    uint32_t nv = n < 2 ? n : 2;
    if (s_match < 0) {
        const char *e = getenv("RECOMP_HF_MATCH");
        s_match = e && *e && *e != '0' ? atoi(e) : 0;
        if (s_match) {
            s_fr[0] = (HfDraw *)calloc(HF_MAXD, sizeof(HfDraw));
            s_fr[1] = (HfDraw *)calloc(HF_MAXD, sizeof(HfDraw));
            if (!s_fr[0] || !s_fr[1]) s_match = 0;
        }
    }
    if (!s_match || s_fn[s_cur] >= HF_MAXD)
        return;
    /* Key: program, primitive, counts, textures. NOT the vertex inputs:
     * 3D draws carry their world transform as constant vertex attributes
     * (a2..a5), which change every frame. RECOMP_HF_MATCH=3: without the
     * textures, =4: program + counts only, =5: with the first vertices'
     * inputs (diagnostics). */
    k = fnv(k, &prog, 4); k = fnv(k, &prim, 4); k = fnv(k, &n, 4); k = fnv(k, &nidx, 4);
    if (s_match != 3 && s_match != 4)
        k = fnv(k, tex, sizeof(void *) * 4);
    if (in && nin && s_match == 5)               /* =5: with the inputs (they change: see the doc) */
        k = fnv(k, in, (size_t)nv * nin * 4 * sizeof(float));
    d = &s_fr[s_cur][s_fn[s_cur]++];
    d->key = k;
    d->cat = (uint8_t)cat;
    memcpy(d->c, consts, sizeof d->c);
    d->nin = (uint8_t)(nin > 16 ? 16 : nin);
    if (in && n)
        memcpy(d->v0, in, (size_t)d->nin * 16);
}

static void match_frame(void)
{
    HfDraw *a = s_fr[s_cur], *b = s_fr[s_cur ^ 1];
    int na = s_fn[s_cur], nb = s_fn[s_cur ^ 1], i, j;
    static uint8_t used[HF_MAXD];
    memset(used, 0, (size_t)nb);
    for (i = 0; i < na; i++) {
        s_acc.d[a[i].cat]++;
        for (j = 0; j < nb; j++)            /* k-th with the key <-> k-th: first unused */
            if (!used[j] && b[j].key == a[i].key)
                break;
        if (j < nb) {
            used[j] = 1;
            s_acc.m[a[i].cat]++;
            if (memcmp(a[i].c, b[j].c, sizeof a[i].c))
                s_acc.moved[a[i].cat]++;
            {   /* which vertex-0 attributes changed, and by how much (max |d|) */
                int at, cc;
                for (at = 0; at < a[i].nin && at < b[j].nin; at++) {
                    float m = 0.0f;
                    for (cc = 0; cc < 4; cc++) {
                        float dd = a[i].v0[at][cc] - b[j].v0[at][cc];
                        if (dd < 0) dd = -dd;
                        if (dd > m) m = dd;
                    }
                    if (m > 0.0f) { s_acc.vch[a[i].cat][at]++; s_acc.vd[a[i].cat][at] += m; }
                }
            }
        }
    }
    s_acc.frames++;
}

/* From the back-end's flip (one per game frame). */
void ssx3_HfFlip(void)
{
    static DWORD t0;
    DWORD now;
    if (s_match <= 0)
        return;
    if (s_fn[s_cur ^ 1])
        match_frame();
    s_cur ^= 1;
    s_fn[s_cur] = 0;
    now = GetTickCount();
    if (now - t0 >= 1000 && s_acc.frames) {
        static const char *nm[3] = { "3D", "2D", "offscreen" };
        char b[256];
        int i, l = 0;
        for (i = 0; i < 3; i++)
            l += snprintf(b + l, sizeof b - (size_t)l, " %s %u/frame matched %.1f%% moved %.1f%%;", nm[i],
                          s_acc.d[i] / s_acc.frames, s_acc.d[i] ? 100.0 * s_acc.m[i] / s_acc.d[i] : 0.0,
                          s_acc.m[i] ? 100.0 * s_acc.moved[i] / s_acc.m[i] : 0.0);
        log_msg(LOG_INFO, "HFMATCH", "%u frames:%s", s_acc.frames, b);
        for (i = 0; i < 3; i++) {
            char v[400];
            int at, vl = 0;
            for (at = 0; at < 16; at++)
                if (s_acc.vch[i][at])
                    vl += snprintf(v + vl, sizeof v - (size_t)vl, " a%d %u%% avg|d| %.3g;", at,
                                   s_acc.m[i] ? 100u * s_acc.vch[i][at] / s_acc.m[i] : 0, s_acc.vd[i][at] / s_acc.vch[i][at]);
            if (vl)
                log_msg(LOG_INFO, "HFMATCH", "  %s vertex 0 changed:%s", nm[i], v);
        }
        memset(&s_acc, 0, sizeof s_acc);
        t0 = now;
    }
}
