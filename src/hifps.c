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
