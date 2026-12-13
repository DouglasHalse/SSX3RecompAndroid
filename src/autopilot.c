/*
 * Autopilot for player 1 (2026-11-09): rides an event on its own, for
 * testing whole courses (rendering, streaming, crashes) without playing.
 *
 * The game tracks every rider's place on the course's AI line -- the line
 * the computer riders follow -- in the rider base (what the rider manager's
 * slots point to; offsets found by scanning player 1's rider in a Snow Jam
 * race, and matching the PS2 decomp's Rider_UpdateAIPathProgress fields):
 *   +0x180  position (world, Z up)          +0x250  velocity
 *   +0x4F0  nearest point on the AI line    +0x500  look-ahead point
 *   +0x528  distance off the line           +0x52C  line heading
 *   +0x530  distance to the finish
 * Each frame (from the player's cheat-detector update, ssx3_overrides.c,
 * on the game thread) the stick is pointed at the computer riders' steer
 * target -- the look-ahead point pulled back toward the line -- and boost
 * is held while the rider is on line. The input goes in through the
 * toolkit's pad report (xbox_PadAuto), so the game sees an ordinary pad and
 * the real one still works for everything else.
 *
 * F8 (live.c) or RECOMP_AUTOPILOT=1 turns it on (kept on through every
 * event until F8 again). RECOMP_AUTOPILOT_GAIN / _PULL / _SIGN tune it.
 */
#include "log.h"
#ifdef _WIN32
#include <windows.h>
#else
#include "platform/win32_compat.h"
#endif
#include "recomp/gen/recomp_types.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

extern void xbox_PadAuto(int pad, int on, int lx, int ly, unsigned analog_mask);
extern uint32_t xbox_TickCountMs(void);
extern int ssx3_InGameMenuUp(void);                  /* ssx3_overrides.c */
extern volatile int g_ssx3_event_entries;            /* game_state.c */
extern int ssx3_RiderPos(int i, float out[3]);       /* game_state.c */
extern int xbox_PadInject(const char *line);

#define PAD_X 0x04u                     /* analog button X = boost */

static volatile LONG s_on = -1;         /* -1 = not read yet */
static volatile LONG s_driving;
static volatile uint32_t s_last_ms;
static int s_done_at = -1, s_told_at = -1;   /* event entry finished / announced */
static int s_zero_at = -1;                    /* event entry whose distance reached 0 */
static float s_line_head;                     /* the line's last heading before its end */
/* Unsticking. The AI line can run where the rider cannot follow it (its
 * nearest point behind a wall at a corner): the computer riders do get
 * past, so their positions are kept as trails (a point every 3 m), and a
 * rider held under 8 km/h for 3 s follows the trail of whichever computer
 * rider passed closest; with none near, Back (the game's reset). */
#define TRAIL_MAX   8192
#define TRAIL_RIDERS 6
static float s_trail[TRAIL_RIDERS][TRAIL_MAX][3];
static int s_trail_n[TRAIL_RIDERS], s_trail_ev = -1;
static int s_follow = -1, s_follow_k;         /* trail being followed, next point */
static uint32_t s_follow_until, s_slow_since;
static int s_moved;                           /* fast once since the start or a reset */
static unsigned s_resets, s_follows;
/* Stuck again where the last reset put us back on the same approach: after
 * the reset hold the stick to one side for 4 s (left first, then right,
 * alternating) -- e.g. the Peak 3 finish funnel in the All Peak Race, which
 * the line takes too tight and the rider overshoots outside the barrier. */
static float s_stuck_at[3];
static int s_stuck_same;                      /* resets at this spot so far */
static uint32_t s_hold_until;
static float s_hold_dir;

static void trail_record(void)
{
    int i;
    float q[3], *l;
    if (s_trail_ev != g_ssx3_event_entries) {
        s_trail_ev = g_ssx3_event_entries;
        memset(s_trail_n, 0, sizeof s_trail_n);
        s_follow = -1;
        s_slow_since = 0;
        s_moved = 0;
    }
    for (i = 1; i < TRAIL_RIDERS; i++) {
        int n = s_trail_n[i];
        if (n >= TRAIL_MAX || !ssx3_RiderPos(i, q))
            continue;
        l = n ? s_trail[i][n - 1] : NULL;
        if (l && (q[0] - l[0]) * (q[0] - l[0]) + (q[1] - l[1]) * (q[1] - l[1])
                 + (q[2] - l[2]) * (q[2] - l[2]) < 300.0f * 300.0f)
            continue;
        memcpy(s_trail[i][n], q, sizeof q);
        s_trail_n[i] = n + 1;
    }
}

/* The trail point nearest to p within 30 m (3D): its rider, or -1. */
static int trail_nearest(const float p[3], int *k_out)
{
    int i, k, best = -1;
    float bd = 3000.0f * 3000.0f;
    for (i = 1; i < TRAIL_RIDERS; i++)
        for (k = 0; k < s_trail_n[i]; k++) {
            const float *t = s_trail[i][k];
            float d = (t[0] - p[0]) * (t[0] - p[0]) + (t[1] - p[1]) * (t[1] - p[1])
                      + (t[2] - p[2]) * (t[2] - p[2]);
            if (d < bd) {
                bd = d;
                best = i;
                *k_out = k;
            }
        }
    return best;
}

/* RECOMP_AUTOPILOT_BOOST=1: keep player 1's boost meter (+0x364, 0..1)
 * full while the autopilot rides -- what a race's own "Unlimited boost"
 * rule gives, for events that have no My Rules (Conquer the Mountain: the
 * All Peak Race needs the speed to clear its gaps). Not the boost cheat:
 * uber level, top speed and line holding stay the game's own. */
static int s_boost_fill = -1;

static float s_gain = 2.5f, s_pull = 0.5f, s_sign = -1.0f;   /* stick right = clockwise seen from above */

static float envf(const char *k, float d)
{
    const char *e = getenv(k);
    return e && *e ? (float)atof(e) : d;
}

int ssx3_AutopilotOn(void)
{
    if (s_on < 0) {
        const char *e = getenv("RECOMP_AUTOPILOT");
        s_gain = envf("RECOMP_AUTOPILOT_GAIN", s_gain);
        s_pull = envf("RECOMP_AUTOPILOT_PULL", s_pull);
        s_sign = envf("RECOMP_AUTOPILOT_SIGN", s_sign) < 0 ? -1.0f : 1.0f;
        InterlockedCompareExchange(&s_on, e && e[0] && e[0] != '0' ? 1 : 0, -1);
        if (s_on)
            log_msg(LOG_INFO, "SETTINGS", "autopilot on for every event (RECOMP_AUTOPILOT)");
    }
    return (int)s_on;
}

/* F8: returns the new setting. */
int ssx3_AutopilotToggle(void)
{
    int on = !ssx3_AutopilotOn();
    InterlockedExchange(&s_on, on);
    if (!on && s_driving) {
        xbox_PadAuto(0, 0, 0, 0, 0);
        InterlockedExchange(&s_driving, 0);
    }
    return on;
}

/* From the input thread (mark.c, every 50 ms): hand the pad back once the
 * rider updates stop (menus, pause, loading). */
void ssx3_AutopilotPoll(void)
{
    if (s_driving && xbox_TickCountMs() - s_last_ms > 250) {
        xbox_PadAuto(0, 0, 0, 0, 0);
        InterlockedExchange(&s_driving, 0);
    }
}

static float wrap_pi(float a)
{
    while (a > 3.14159265f)
        a -= 6.28318531f;
    while (a < -3.14159265f)
        a += 6.28318531f;
    return a;
}

/* Player 1's rider base, once per game frame. */
void ssx3_AutopilotStep(uint32_t r)
{
    static uint32_t last_log;
    float px, py, nx, ny, lx, ly, vx, vy, tx, ty, head, want, err, off, stick;
    unsigned boost;
    uint32_t now;

    if (!ssx3_AutopilotOn())
        return;
    if (s_boost_fill < 0) {
        const char *e = getenv("RECOMP_AUTOPILOT_BOOST");
        s_boost_fill = e && e[0] && e[0] != '0';
        if (s_boost_fill)
            log_msg(LOG_INFO, "SETTINGS", "autopilot keeps the boost meter full (RECOMP_AUTOPILOT_BOOST)");
    }
    /* Not on the briefing, pause, results or the replay that follows (the
     * rider updates go on under those screens, and X would press there). */
    /* ... and not after the finish line (the replay rewinds the distance)
     * until the next event or restart. The distance also reaches 0 at the
     * end of each section of a long race (the All Peak Race has several
     * lines) and then starts again from the next one's length: so it is
     * the finish only once a menu (the results) comes up while it is 0. */
    if (s_done_at != g_ssx3_event_entries) {
        float d = MEMF(r + 0x530);
        if (d <= 0.0f && s_zero_at != g_ssx3_event_entries)
            s_zero_at = g_ssx3_event_entries;
        else if (d > 0.0f && s_zero_at == g_ssx3_event_entries) {
            s_zero_at = -1;
            log_msg(LOG_INFO, "PLAY", "autopilot: next section (%.0f m to its end)", d / 100.0f);
        }
        if (s_zero_at == g_ssx3_event_entries && ssx3_InGameMenuUp()) {
            s_done_at = g_ssx3_event_entries;
            log_msg(LOG_INFO, "PLAY", "autopilot: over the finish line");
        }
    }
    if (ssx3_InGameMenuUp() || s_done_at == g_ssx3_event_entries) {
        if (s_driving) {
            xbox_PadAuto(0, 0, 0, 0, 0);
            InterlockedExchange(&s_driving, 0);
        }
        return;
    }
    if (s_boost_fill && isfinite(MEMF(r + 0x364)))
        MEMF(r + 0x364) = 1.0f;
    px = MEMF(r + 0x180); py = MEMF(r + 0x184);
    nx = MEMF(r + 0x4F0); ny = MEMF(r + 0x4F4);
    lx = MEMF(r + 0x500); ly = MEMF(r + 0x504);
    vx = MEMF(r + 0x250); vy = MEMF(r + 0x254);
    off = MEMF(r + 0x528);
    if (!isfinite(px) || !isfinite(nx) || !isfinite(lx) || !isfinite(vx))
        return;
    /* The computer riders' steer target: look-ahead plus part of the way
     * back to the line. */
    tx = lx + s_pull * (nx - px);
    ty = ly + s_pull * (ny - py);
    if (vx * vx + vy * vy > 200.0f * 200.0f)
        head = atan2f(vy, vx);
    else
        head = atan2f(ly - ny, lx - nx);   /* standing: the line's heading */
    want = atan2f(ty - py, tx - px);
    now = xbox_TickCountMs();
    trail_record();
    {
        float p3[3] = { px, py, MEMF(r + 0x188) };
        float kmh = sqrtf(vx * vx + vy * vy) * 0.036f;
        if (kmh > 20.0f)
            s_moved = 1;
        if (kmh >= 8.0f || !s_moved)
            s_slow_since = 0;
        else if (!s_slow_since)
            s_slow_since = now;
        else if (now - s_slow_since > 3000) {
            int k = 0, i = s_follow < 0 ? trail_nearest(p3, &k) : -1, j;
            char diag[512];
            int dl = 0;
            s_slow_since = 0;
            for (j = 1; j < TRAIL_RIDERS; j++) {
                float q[3], bd = 1e30f;
                int ok = ssx3_RiderPos(j, q), kk;
                for (kk = 0; kk < s_trail_n[j]; kk++) {
                    const float *t = s_trail[j][kk];
                    float d = (t[0] - px) * (t[0] - px) + (t[1] - py) * (t[1] - py) + (t[2] - p3[2]) * (t[2] - p3[2]);
                    if (d < bd) bd = d;
                }
                dl += snprintf(diag + dl, sizeof diag - (size_t)dl, " r%d: %s%.0f m, trail %d nearest %.0f m;", j,
                               ok ? "" : "(no rider) ", ok ? sqrtf((q[0] - px) * (q[0] - px) + (q[1] - py) * (q[1] - py)
                               + (q[2] - p3[2]) * (q[2] - p3[2])) / 100.0f : 0.0f, s_trail_n[j],
                               bd < 1e29f ? sqrtf(bd) / 100.0f : -1.0f);
                if (dl >= (int)sizeof diag - 1) break;
            }
            log_msg(LOG_INFO, "PLAY", "autopilot: stuck at (%.0f %.0f %.0f) line (%.0f %.0f) ahead (%.0f %.0f) --%s",
                    px / 100.0f, py / 100.0f, p3[2] / 100.0f, nx / 100.0f, ny / 100.0f, lx / 100.0f, ly / 100.0f, diag);
            if (i > 0) {
                s_follow = i;
                s_follow_k = k;
                s_follow_until = now + 20000;
                s_follows++;
                log_msg(LOG_INFO, "PLAY", "autopilot: stuck, following computer rider %d's trail "
                        "(%u time(s) so far)", i, s_follows);
            } else {
                float dx = px - s_stuck_at[0], dy = py - s_stuck_at[1], dz = p3[2] - s_stuck_at[2];
                if (s_resets && dx * dx + dy * dy + dz * dz < 4000.0f * 4000.0f)
                    s_stuck_same++;
                else
                    s_stuck_same = 0;
                memcpy(s_stuck_at, p3, sizeof p3);
                s_follow = -1;
                s_moved = 0;
                s_resets++;
                xbox_PadInject("back:200");
                if (s_stuck_same > 0) {
                    s_hold_dir = (s_stuck_same & 1) ? -1.0f : 1.0f;
                    s_hold_until = now + 600 + 4000;   /* the reset takes a moment */
                }
                log_msg(LOG_INFO, "PLAY", "autopilot: stuck, reset (%u so far)%s", s_resets,
                        s_stuck_same > 0 ? (s_hold_dir > 0 ? ", then right for 4 s" : ", then left for 4 s") : "");
            }
        }
        if (s_follow > 0) {
            const float *t;
            int n = s_trail_n[s_follow];
            /* the next point at least 8 m ahead */
            while (s_follow_k < n - 1) {
                t = s_trail[s_follow][s_follow_k];
                if ((t[0] - px) * (t[0] - px) + (t[1] - py) * (t[1] - py) > 800.0f * 800.0f)
                    break;
                s_follow_k++;
            }
            if (s_follow_k >= n - 1 || (now > s_follow_until && fabsf(off) < 500.0f)) {
                s_follow = -1;
                log_msg(LOG_INFO, "PLAY", "autopilot: back on the line");
            } else {
                t = s_trail[s_follow][s_follow_k];
                want = atan2f(t[1] - py, t[0] - px);
            }
        }
    }
    /* Past the end of a section's line the look-ahead sits on its last
     * point and the rider would circle it; the game hands over the next
     * line only near its start, so ride on in the line's last direction. */
    /* The last stretch of a section of a long race: the line leads up into
     * that peak's own finish area, which the All Peak Race passes by and
     * goes on downhill. Once the rider is below the look-ahead point (got
     * past the fence downward), it must not climb back to the line's end. */
    {
        float d = MEMF(r + 0x530), rz = MEMF(r + 0x188), lz = MEMF(r + 0x508);
        static int s_told_climb = -1;
        if (d > 0.0f && d < 8000.0f && s_follow < 0 && isfinite(lz) && fabsf(lz - rz) < 50000.0f
                && lz - rz > 300.0f) {
            want = head + (MEMF(r + 0x258) > 50.0f ? -0.6f : 0.0f);
            if (s_told_climb != g_ssx3_event_entries) {
                s_told_climb = g_ssx3_event_entries;
                log_msg(LOG_INFO, "PLAY", "autopilot: end of a section %.0f m above the rider: going on "
                        "downhill (%.0f m to its end)", (lz - rz) / 100.0f, d / 100.0f);
            }
        }
    }
    if (MEMF(r + 0x530) > 0.0f) {
        if ((lx - nx) * (lx - nx) + (ly - ny) * (ly - ny) > 100.0f * 100.0f)
            s_line_head = atan2f(ly - ny, lx - nx);
    } else if (s_follow < 0) {
        /* Shortly past the end (the gap before the next section's line
         * starts): on in the line's last direction. Well past it (the rider
         * left the course, e.g. round the Peak 3 finish arch instead of
         * through it), that direction can point uphill: go down instead --
         * straight while descending or on the flat (turning there circles
         * around finish areas), turning right only while climbing (the All
         * Peak Race carries on right, past the Mid Station sign beside the
         * Peak 3 arch). */
        float vz = MEMF(r + 0x258);
        if (MEMF(r + 0x530) > -6000.0f)
            want = s_line_head;
        else
            want = head + (vz > 50.0f ? -0.6f : 0.0f);
    }
    err = wrap_pi(want - head);
    stick = err * s_gain * s_sign;
    if (stick > 1.0f)
        stick = 1.0f;
    if (stick < -1.0f)
        stick = -1.0f;
    boost = fabsf(err) < 0.35f && (fabsf(off) < 800.0f || s_follow > 0) ? PAD_X : 0;
    if (s_hold_until && (int32_t)(s_hold_until - now) > 0) {
        stick = s_hold_dir;                    /* +1 = right on the pad */
        boost = 0;
        xbox_PadAuto(0, 1, (int)(stick * 32767.0f), 0, boost);
    } else {
        s_hold_until = 0;
        xbox_PadAuto(0, 1, (int)(stick * 32767.0f), 0, boost);
    }
    s_last_ms = now;
    if (!s_driving)
        InterlockedExchange(&s_driving, 1);
    if (s_told_at != g_ssx3_event_entries) {
        s_told_at = g_ssx3_event_entries;
        log_msg(LOG_INFO, "PLAY", "autopilot riding (%.0f m to the finish)", MEMF(r + 0x530) / 100.0f);
    }
    if (now - last_log >= 5000) {
        last_log = now;
        log_msg(LOG_DEBUG, "PLAY", "autopilot: %.0f m to go, %.1f m off the line, heading error %.0f deg, "
                "stick %.2f, boost %s (strength %.2f), %.0f km/h, climb %.1f m/s, at (%.0f %.0f %.0f), ahead z %.0f", MEMF(r + 0x530) / 100.0f, off / 100.0f,
                err * 57.29578f, stick, boost ? "held" : "off", MEMF(r + 0x368),
                sqrtf(vx * vx + vy * vy) * 0.036f, MEMF(r + 0x258) / 100.0f,
                px / 100.0f, py / 100.0f, MEMF(r + 0x188) / 100.0f, MEMF(r + 0x508) / 100.0f);
    }
}
