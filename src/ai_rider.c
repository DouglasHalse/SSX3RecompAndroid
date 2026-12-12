/*
 * AI rider (docs/AI-RIDER.md): player 1 ridden by the game's own
 * computer-rider AI.
 *
 * Every rider produces its control input for a frame as an 8-byte record
 * through vtable slot 0x50: the Player class (vtable 0x00282B08) from its
 * pad, sub_0001C430; the ComputerRider class (0x00282520) from its AI,
 * sub_0001A330. Both are wrapped (ssx3_overrides.c) and end up here with
 * the rider object and the record after the original has filled it.
 *
 * RECOMP_AI_TRACE=1: per rider, every 500 ms, the record's dwords and the
 * bits of dword 0 seen set since the last line ([AIREC]).
 *
 * RECOMP_AI_PILOT=1: player 1 rides on the computer-rider AI. A "shadow"
 * ComputerRider -- only the AI's own fields (this+0xE70..0xFB3, all the AI
 * touches directly besides its vbptr at +0x28) in guest memory -- has its
 * vbptr pointed at player 1's rider base, so the AI's code reads and
 * steers player 1's rider. After the Player's own sub_0001C430 has filled
 * the record from the pad, the AI's sub_0001A330 overwrites it from the
 * shadow (docs/ai-rider-notes.md, "feasibility"). Rebuilt for every new
 * rider base (each race). States the AI leaves neutral (3, 9-12) keep the
 * pad's record. Skill: computer rider index 1's (the best), copied from
 * the skill table's globals; the skill setup itself (sub_000169B0) is not
 * run because it also writes the rider's rubber-band fields.
 */
#include "log.h"
#ifdef _WIN32
#include <windows.h>
#else
#include "platform/win32_compat.h"
#endif
#include "recomp/gen/recomp_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

extern uint32_t ssx3_RiderObj(int i);             /* game_state.c */
extern uint32_t xbox_TickCountMs(void);
extern uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment);
extern void sub_000196E0(void);                   /* ComputerRider: AI fields init */
extern void sub_0001A330_gen(void);               /* ComputerRider: input record */
extern void sub_000217D0(void);                   /* rider state (on the base) */

#define AIR_RIDERS 8
#define AIR_SHADOW_SIZE 0x1000                    /* > 0xFB4, the AI's fields */
#define AIR_VTABLE      0x00282570u               /* ComputerRider's own vtable */

extern int ssx3_InGameMenuUp(void);               /* ssx3_overrides.c */
extern volatile int g_ssx3_event_entries;         /* game_state.c */

extern int ssx3_AutopilotOn(void);                 /* autopilot.c */
extern int ssx3_AutopilotToggle(void);

static int s_pilot = -1;
/* RECOMP_AI_PILOT_CATCHUP=<scale> (e.g. 1.3): player 1's speed scale
 * (base+0x36C, which the physics multiply by) pinned while the pilot rides
 * -- what the rubber band gives a computer rider far behind the leader:
 * sub_193B0's target is 1.1 * (1 + (gap - threshold) / threshold), no upper
 * clamp, approached by sub_1F290 at 0.05/s. For the All Peak time challenge
 * (the AI's normal pace does not make 25:00); normal races leave it off. */
static float s_catchup = -1.0f;
/* Fallback at a section end (All Peak Race): the AI line of a section ends
 * inside that peak's own finish funnel, fenced off in this race, and the
 * AI (and its own reset) keeps riding into the fence. With no progress
 * for 20 s within 100 m of a section's end, the autopilot's generic
 * recovery (src/autopilot.c: reset, side holds, downhill past a line's
 * end) rides until the game hands over the next section, then the AI again. */
static int s_fb_ev = -1, s_fallback;
static uint32_t s_sticky_path;                    /* continuation in force (below) */
void ssx3_AiPilotPathCheck(uint32_t base, uint32_t before);
static float s_best_d, s_fb_d;
static uint32_t s_best_ms;
static int s_punch_all = -1;                      /* RECOMP_AI_PILOT_PUNCH, default 1 */
static volatile int s_in_pilot;                   /* the AI is running for player 1 */
static int s_zero_at = -1, s_done_at = -1;        /* event entry at 0 m / finished */
/* What the AI did this event, from the records it wrote (states and bits
 * per docs/ai-rider-notes.md section 1). */
static struct air_stats {
    int ev;
    unsigned frames, st_frames[9], boost, punches, jumps, tricks, resets;
    uint32_t prev0;
    uint32_t prev_st;
} s_sts[AIR_RIDERS];                              /* per rider slot; 0 = player 1 */

static void stats_add(int slot, uint32_t st, uint32_t r0)
{
    struct air_stats *sp = &s_sts[slot];
#define s_st (*sp)
    if (s_st.ev != g_ssx3_event_entries + 1) {    /* +1: 0 = never used */
        memset(&s_st, 0, sizeof s_st);
        s_st.ev = g_ssx3_event_entries + 1;
        s_st.prev_st = 0xFFFFFFFFu;
    }
    s_st.frames++;
    if (st < 9)
        s_st.st_frames[st]++;
    if (st == 0 && (r0 & 0x20000u))
        s_st.boost++;
    if (st == 0 && (r0 & 0xC0000u) && !(s_st.prev_st == 0 && (s_st.prev0 & 0xC0000u)))
        s_st.punches++;
    if (st == 2 && s_st.prev_st != 2)
        s_st.jumps++;
    if ((st == 4 || st == 5) && ((r0 >> 16) & 0xFF) != 0xFF
        && !((s_st.prev_st == 4 || s_st.prev_st == 5) && ((s_st.prev0 >> 16) & 0xFF) == ((r0 >> 16) & 0xFF)))
        s_st.tricks++;
    if ((r0 & 0x1000u) && !(s_st.prev0 & 0x1000u))
        s_st.resets++;
    s_st.prev0 = r0;
    s_st.prev_st = st;
#undef s_st
}

/* At player 1's finish: what each rider's brain did this event, and how
 * far each still had to go (the race order). */
static void stats_log(void)
{
    int i;
    for (i = 0; i < AIR_RIDERS; i++) {
        const struct air_stats *sp = &s_sts[i];
        uint32_t b = ssx3_RiderObj(i);
        if (sp->ev != g_ssx3_event_entries + 1 || !b)
            continue;
        log_msg(LOG_INFO, "AIPILOT", "event done, r%d %s: %.0f m to go, %u frames (riding %u, crouch %u, "
                "air %u, trick %u, gate %u, crashed %u), boost %u frames, punches %u, jumps %u, tricks %u, "
                "resets %u", i, i ? "computer" : "player 1 (AI pilot)", MEMF(b + 0x530) / 100.0f, sp->frames,
                sp->st_frames[0], sp->st_frames[2], sp->st_frames[4], sp->st_frames[5], sp->st_frames[6],
                sp->st_frames[8], sp->boost, sp->punches, sp->jumps, sp->tricks, sp->resets);
    }
}
static uint32_t s_shadow, s_shadow_base;          /* guest address, base bound to */


static int s_trace = -1;
static struct {
    uint32_t or0, last0, last1, last_ms, n;
} s_rec[AIR_RIDERS];

/* The rider object's virtual base (the rider data), as the game computes it. */
static uint32_t rider_base(uint32_t self)
{
    uint32_t vbp = MEM32(self + 0x28);
    return self + 0x28 + MEM32(vbp + 4);
}

static int rider_slot(uint32_t base)
{
    int i;
    for (i = 0; i < AIR_RIDERS; i++)
        if (ssx3_RiderObj(i) == base)
            return i;
    return -1;
}

/* thiscall into guest code from the game thread (inside a wrapper): args
 * pushed right to left, a dummy return address, ecx = this. */
static void guest_thiscall1(void (*fn)(void), uint32_t self, uint32_t arg)
{
    uint32_t esp = g_esp;
    PUSH32(g_esp, arg);
    PUSH32(g_esp, 0);
    g_ecx = self;
    fn();
    g_esp = esp;
}

static void guest_thiscall0(void (*fn)(void), uint32_t self)
{
    uint32_t esp = g_esp;
    PUSH32(g_esp, 0);
    g_ecx = self;
    fn();
    g_esp = esp;
}

static uint32_t rider_state(uint32_t base)
{
    uint32_t esp = g_esp, eax = g_eax, r;
    PUSH32(g_esp, 0);
    g_ecx = base;
    sub_000217D0();
    r = g_eax;
    g_esp = esp;
    g_eax = eax;
    return r;
}

/* Bind the shadow AI to a rider base (player 1's in this race). */
static int shadow_bind(uint32_t base)
{
    uint32_t vbt;
    if (!s_shadow) {
        s_shadow = xbox_HeapAlloc(AIR_SHADOW_SIZE + 16, 16);
        if (!s_shadow) {
            log_msg(LOG_ERROR, "AIPILOT", "no guest memory for the AI");
            s_pilot = 0;
            return 0;
        }
    }
    if (s_shadow_base == base)
        return 1;
    memset((void *)&MEM8(s_shadow), 0, AIR_SHADOW_SIZE + 16);
    vbt = s_shadow + AIR_SHADOW_SIZE;
    ST32(vbt, 0xFFFFFFE8u);                        /* vbtable[0]: -0x18, as the real one */
    ST32(vbt + 4, base - (s_shadow + 0x28));       /* vbtable[1]: to the rider base */
    ST32(s_shadow, AIR_VTABLE);
    ST32(s_shadow + 0x28, vbt);
    guest_thiscall0(sub_000196E0, s_shadow);
    ST32(s_shadow + 0xE78, MEM32(0x002FC738u));    /* skill of computer rider index 1 */
    ST32(s_shadow + 0xE7C, MEM32(0x002FC73Cu));
    s_shadow_base = base;
    log_msg(LOG_INFO, "AIPILOT", "player 1 rides on the computer-rider AI (shadow %08X -> rider %08X, "
            "skill %.0f / %.1f, speed scale %.2f)", s_shadow, base, MEMF(s_shadow + 0xE78),
            MEMF(s_shadow + 0xE7C), MEMF(base + 0x36C));
    return 1;
}

static void pilot(uint32_t self, uint32_t rec)
{
    uint32_t base = rider_base(self), st, pad0, pad1;
    if (s_pilot < 0) {
        const char *e = getenv("RECOMP_AI_PILOT");
        s_pilot = e && e[0] && e[0] != '0';
    }
    if (!s_pilot || base != ssx3_RiderObj(0))
        return;
    /* Not after the finish (the replay behind the results replays the
     * race; its rider must keep its recorded input): the finish is a
     * distance of 0 with a menu (race end, results) up -- a long race's
     * sections also reach 0 on the way. */
    if (s_done_at == g_ssx3_event_entries)
        return;
    if (MEMF(base + 0x530) <= 0.0f)
        s_zero_at = g_ssx3_event_entries;
    else if (s_zero_at == g_ssx3_event_entries)
        s_zero_at = -1;
    if (ssx3_InGameMenuUp()) {
        if (s_zero_at == g_ssx3_event_entries) {
            s_done_at = g_ssx3_event_entries;
            stats_log();
        }
        return;
    }
    if (!shadow_bind(base))
        return;
    if (s_catchup < 0.0f) {
        const char *e = getenv("RECOMP_AI_PILOT_CATCHUP");
        s_catchup = e && *e ? (float)atof(e) : 0.0f;
        if (s_catchup > 0.0f)
            log_msg(LOG_INFO, "AIPILOT", "catch-up speed scale %.2f (RECOMP_AI_PILOT_CATCHUP)", s_catchup);
    }
    if (s_catchup > 0.0f)
        MEMF(base + 0x36C) = s_catchup;
    {
        float d = MEMF(base + 0x530);
        uint32_t now = xbox_TickCountMs();
        if (s_fb_ev != g_ssx3_event_entries) {
            s_fb_ev = g_ssx3_event_entries;
            s_fallback = 0;
            s_best_d = d;
            s_best_ms = now;
        }
        if (s_fallback) {
            if (d > s_fb_d + 20000.0f) {          /* the next section's line */
                s_fallback = 0;
                if (ssx3_AutopilotOn())
                    ssx3_AutopilotToggle();
                s_best_d = d;
                s_best_ms = now;
                log_msg(LOG_INFO, "AIPILOT", "next section (%.0f m): the AI rides again", d / 100.0f);
            } else
                return;                           /* the autopilot's pad input */
        } else if (d < s_best_d - 300.0f || d > s_best_d + 20000.0f) {
            s_best_d = d;                         /* progress, or a new section */
            s_best_ms = now;
        } else if (s_sticky_path) {
            s_best_ms = now;                      /* crossing to a continuation: no fallback */
        } else if (d < 10000.0f && now - s_best_ms > 20000) {
            s_fallback = 1;
            s_fb_d = d;
            if (!ssx3_AutopilotOn())
                ssx3_AutopilotToggle();
            log_msg(LOG_INFO, "AIPILOT", "no progress for 20 s %.0f m before a section's end: "
                    "the autopilot's recovery takes over", d / 100.0f);
            return;
        }
    }
    /* The dead-end look-ahead also runs from here, 4 times a second: the
     * game calls its chooser only when the rider is > 5 m off its line, at
     * a fork or 2 m before a path's end -- on a path followed well that is
     * too late to turn off before the fence (ERA5: switched 82 m before
     * the end with the next path 90 m to the side). */
    {
        static uint32_t last_ms;
        uint32_t now = xbox_TickCountMs();
        if (now - last_ms >= 250) {
            last_ms = now;
            ssx3_AiPilotPathCheck(base, MEM32(base + 0xA78));
        }
    }
    st = rider_state(base);
    if (st == 3 || st > 8)
        return;                                   /* the AI gives neutral input there */
    pad0 = MEM32(rec);
    pad1 = MEM32(rec + 4);
    s_in_pilot = 1;
    guest_thiscall1(sub_0001A330_gen, s_shadow, rec);
    s_in_pilot = 0;
    stats_add(0, st, MEM32(rec));
    (void)pad0; (void)pad1;
}

/* The punch decision (sub_000191C0) only punches riders whose rivalry
 * level, sub_0004BF80(own character, other's), is >= 3 -- the table at
 * 0x003475B2, except that the human player always counts 3. So computer
 * riders always punch the player, but with player 1 on the AI the others
 * would rarely qualify. While the AI runs for player 1 every opponent
 * counts as a rival, the way the AI sees a human (RECOMP_AI_PILOT_PUNCH=0:
 * the table as is). Called by the sub_0004BF80 wrapper with its result. */
uint32_t ssx3_AiPilotRivalry(uint32_t level)
{
    if (!s_in_pilot)
        return level;
    if (s_punch_all < 0) {
        const char *e = getenv("RECOMP_AI_PILOT_PUNCH");
        s_punch_all = !(e && e[0] == '0');
    }
    return s_punch_all && (int32_t)level < 3 ? 3 : level;
}

/* Path forks: every rider scores a fork's branches through base-vtable
 * slot 0x4C (sub_35B30 at 0x35D0E). ComputerRider: sub_18C20 (through the
 * vtordisp thunk 0x198E0, ecx = the rider base) -- it reaches the AI's
 * fields at fixed negative offsets from ecx (-0xFD0 .. -0x14D) and the
 * rider data through the vbptr at ecx-0xFA8; Player: sub_11760, a flat
 * 0.0 -- so a Player always takes the default branch (into the Peak 3
 * finish funnel in the All Peak Race, fenced off there). While the pilot
 * rides player 1, the Player's scorer is replaced by the AI's run on the
 * shadow: ecx = shadow + 0xFD0 puts those negative offsets on the shadow's
 * AI fields and its vbptr on player 1's base. Returns the ecx to use, or 0
 * for the Player's own 0.0. */
uint32_t ssx3_AiPilotForkThis(uint32_t base)
{
    static int told_ev = -1;
    if (s_pilot <= 0 || !s_shadow || s_shadow_base != base || s_done_at == g_ssx3_event_entries)
        return 0;
    if (told_ev != g_ssx3_event_entries) {
        told_ev = g_ssx3_event_entries;
        log_msg(LOG_INFO, "AIPILOT", "player 1's path forks scored by the AI");
    }
    return s_shadow + 0xFD0;
}

/* The fork chooser (sub_35B30) asks base vfunc 0x20 (sub_118D0: byte
 * base+0x844 == 0, i.e. "not a human") before it scores a fork at all, so a
 * human rider always takes the default branch. For that one call
 * (returning to 0x00035CFD) player 1 counts as a computer rider while the
 * pilot rides; every other use of the flag stays as it is. */
int ssx3_AiPilotForkAsk(uint32_t base, uint32_t ret_va)
{
    return ret_va == 0x00035CFDu && ssx3_AiPilotForkThis(base) != 0;
}

/* ---- Path continuation past a dead end (docs/ai-path-notes.md) ----
 * The path manager (0x371C98) holds one stream chunk's AI paths: count
 * [0x371CA0], array [0x371CA4], 0x40 bytes each (+0x0C node count, +0x10
 * start point, +0x1C nodes {unit direction xyz, segment length}). When a
 * rider nears the end of its path (or is > 5 m off it, or crosses a fork)
 * the chooser sub_35B30 looks at only the 6 paths whose bounding boxes are
 * nearest the look-ahead point. At the finish of a peak's race inside the
 * All Peak Race those 6 are all finish lanes that end in the fenced funnel;
 * the path that carries on (ERA5's ai4, 41-57 m to the side) ranks 8th, so
 * the rider keeps a lane and rides into the fence. After the chooser has
 * run for player 1 (while the pilot rides) and kept a DEAD-END path (no
 * other path, siblings ending at the same place aside, passes within 5 m
 * of its end) with < 60 m left, the same choice is
 * made over ALL paths: not paths ending at the same place (the sibling
 * lanes), not ones the look-ahead point is near the end of, the lowest
 * distance as the game measures it (|la - point ahead|^2 + |pos - nearest|^2,
 * simplified to the distance of la and pos to the path), then the game's
 * own switch: a78 = path, [a7c+0x14] = -1 (the frame's update projects). */
#define PATH_MGR_N   0x00371CA0u
#define PATH_MGR_ARR 0x00371CA4u
#define PATH_SIZE    0x40u

static float path_len(uint32_t p)
{
    uint32_t n = MEM32(p + 0x0C), nodes = MEM32(p + 0x1C), i;
    float len = 0.0f;
    if (n > 100000 || !nodes)
        return 0.0f;
    for (i = 0; i < n; i++)
        len += MEMF(nodes + i * 16 + 12);
    return len;
}

static void path_end(uint32_t p, float out[3])
{
    uint32_t n = MEM32(p + 0x0C), nodes = MEM32(p + 0x1C), i;
    out[0] = MEMF(p + 0x10); out[1] = MEMF(p + 0x14); out[2] = MEMF(p + 0x18);
    if (n > 100000 || !nodes)
        return;
    for (i = 0; i < n; i++) {
        float l = MEMF(nodes + i * 16 + 12);
        out[0] += MEMF(nodes + i * 16) * l;
        out[1] += MEMF(nodes + i * 16 + 4) * l;
        out[2] += MEMF(nodes + i * 16 + 8) * l;
    }
}

/* Nearest point of path p to q: distance along the path, squared distance. */
static void path_project(uint32_t p, const float q[3], float *along, float *d2)
{
    uint32_t n = MEM32(p + 0x0C), nodes = MEM32(p + 0x1C), i;
    float a[3] = { MEMF(p + 0x10), MEMF(p + 0x14), MEMF(p + 0x18) }, acc = 0.0f;
    *along = 0.0f;
    *d2 = (q[0] - a[0]) * (q[0] - a[0]) + (q[1] - a[1]) * (q[1] - a[1]) + (q[2] - a[2]) * (q[2] - a[2]);
    if (n > 100000 || !nodes)
        return;
    for (i = 0; i < n; i++) {
        float dx = MEMF(nodes + i * 16), dy = MEMF(nodes + i * 16 + 4), dz = MEMF(nodes + i * 16 + 8);
        float l = MEMF(nodes + i * 16 + 12), t, c[3], e;
        t = (q[0] - a[0]) * dx + (q[1] - a[1]) * dy + (q[2] - a[2]) * dz;
        if (t < 0.0f) t = 0.0f;
        if (t > l) t = l;
        c[0] = a[0] + dx * t; c[1] = a[1] + dy * t; c[2] = a[2] + dz * t;
        e = (q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]) + (q[2] - c[2]) * (q[2] - c[2]);
        if (e < *d2) {
            *d2 = e;
            *along = acc + t;
        }
        a[0] += dx * l; a[1] += dy * l; a[2] += dz * l;
        acc += l;
    }
}

/* The point `at` along path p (clamped to its ends). */
static void path_point(uint32_t p, float at, float out[3])
{
    uint32_t n = MEM32(p + 0x0C), nodes = MEM32(p + 0x1C), i;
    out[0] = MEMF(p + 0x10); out[1] = MEMF(p + 0x14); out[2] = MEMF(p + 0x18);
    if (n > 100000 || !nodes)
        return;
    for (i = 0; i < n && at > 0.0f; i++) {
        float l = MEMF(nodes + i * 16 + 12), t = at < l ? at : l;
        out[0] += MEMF(nodes + i * 16) * t;
        out[1] += MEMF(nodes + i * 16 + 4) * t;
        out[2] += MEMF(nodes + i * 16 + 8) * t;
        at -= l;
    }
}

static float dist2(const float a[3], const float b[3])
{
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

/* A continuation chosen here stays in force until the rider reaches it:
 * being far from it, the rider counts as > 5 m off its line and the
 * game's chooser runs every second -- and picks the nearest finish lane
 * again. So a switch back to a lane ending where the dead end did is
 * undone (s_sticky_*), until the rider is within 10 m of the new path. */
static float s_sticky_end[3];
static int s_sticky_ev = -1;

/* After sub_35B30 for a rider; `before` = its AI path before the call. */
void ssx3_AiPilotPathCheck(uint32_t base, uint32_t before)
{
    uint32_t cur = MEM32(base + 0xA78), n = MEM32(PATH_MGR_N), arr = MEM32(PATH_MGR_ARR), i, best = 0;
    float pos[3], la[3], vel[3], sp, cur_end[3], along, d2, len, bestd = 1e30f;
    if (!cur || !arr || n == 0 || n > 4096 || ssx3_AiPilotForkThis(base) == 0)
        return;
    pos[0] = MEMF(base + 0x180); pos[1] = MEMF(base + 0x184); pos[2] = MEMF(base + 0x188);
    if (s_sticky_path && s_sticky_ev == g_ssx3_event_entries
            && s_sticky_path >= arr && s_sticky_path < arr + n * PATH_SIZE) {
        float sa, sd2, ce[3];
        path_project(s_sticky_path, pos, &sa, &sd2);
        if (sd2 < 1000.0f * 1000.0f) {
            s_sticky_path = 0;                    /* on it: the game's own choice again */
            log_msg(LOG_INFO, "AIPILOT", "reached the continuation path");
        } else if (cur != s_sticky_path) {
            path_end(cur, ce);
            if (dist2(ce, s_sticky_end) < 4000.0f * 4000.0f) {
                ST32(base + 0xA78, s_sticky_path);   /* back onto the continuation */
                ST32(MEM32(base + 0xA7C) + 0x14, 0xFFFFFFFFu);
                return;
            }
            s_sticky_path = 0;                    /* a different path altogether: fine */
        } else
            return;
    }
    if (cur != before)
        return;
    vel[0] = MEMF(base + 0x250); vel[1] = MEMF(base + 0x254); vel[2] = MEMF(base + 0x258);
    len = path_len(cur);
    path_project(cur, pos, &along, &d2);
    if (len - along > 15000.0f)
        return;                                   /* not near this path's end */
    path_end(cur, cur_end);
    /* A path continues from here (it passes within 5 m of this one's end,
     * anywhere along it, and is not a sibling ending at the same place):
     * the game's own choice will find it -- not a dead end. */
    for (i = 0; i < n; i++) {
        uint32_t p = arr + i * PATH_SIZE;
        float pe[3], pa, pd2;
        if (p == cur)
            continue;
        path_end(p, pe);
        if (dist2(pe, cur_end) < 4000.0f * 4000.0f)
            continue;
        path_project(p, cur_end, &pa, &pd2);
        if (pd2 < 500.0f * 500.0f && pa < path_len(p) - 200.0f)
            return;
    }
    sp = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    for (i = 0; i < 3; i++)
        la[i] = pos[i] + (sp > 1.0f ? vel[i] * (796.0f / sp) : 0.0f);
    /* Aim at the race route: the rider's TRACK path (base+0xA74, the line
     * the distance to the finish is measured along; it runs on through a
     * course's finish where the AI lanes stop) 60 m ahead of the rider. The
     * AI path passing closest to that point is the continuation -- not just
     * the nearest line, which can be another event's (a halfpipe's). */
    {
        uint32_t tr = MEM32(base + 0xA74), tn = MEM32(0x00371CA8u), ta = MEM32(0x00371CACu);
        if (tr && ta && tr >= ta && tr < ta + tn * 0x3Cu) {
            float tal, td2;
            path_project(tr, pos, &tal, &td2);
            path_point(tr, tal + 6000.0f, la);
        }
    }
    for (i = 0; i < n; i++) {
        uint32_t p = arr + i * PATH_SIZE;
        float pe[3], pa, pd2, pd2b, plen;
        if (p == cur)
            continue;
        path_end(p, pe);
        if (dist2(pe, cur_end) < 4000.0f * 4000.0f)
            continue;                             /* ends where this one does: a sibling lane */
        plen = path_len(p);
        path_project(p, la, &pa, &pd2);
        if (pa >= plen - 200.0f || pd2 > 15000.0f * 15000.0f)
            continue;                             /* near its own end, or > 150 m away */
        path_project(p, pos, &pa, &pd2b);
        if (pd2 + pd2b < bestd) {
            bestd = pd2 + pd2b;
            best = p;
        }
    }
    if (!best)
        return;
    ST32(base + 0xA78, best);
    ST32(MEM32(base + 0xA7C) + 0x14, 0xFFFFFFFFu);
    s_sticky_path = best;
    s_sticky_ev = g_ssx3_event_entries;
    memcpy(s_sticky_end, cur_end, sizeof cur_end);
    log_msg(LOG_INFO, "AIPILOT", "dead-end path %u (%.0f m left): on to path %u, %.0f m away "
            "(not among the chooser's 6 nearest)", (cur - arr) / PATH_SIZE, (len - along) / 100.0f,
            (best - arr) / PATH_SIZE, sqrtf(bestd * 0.5f) / 100.0f);
}

/* A new section's path set has streamed in (sub_12B30): the game puts
 * every rider on its slot's START-GRID path (sub_356A0), wherever the rider
 * is -- mid-race in the All Peak Race the rider is nowhere near that
 * course's start gate and steers back to it, into the gate's fences. If
 * player 1 is more than 30 m from that path, take the nearest path that
 * leads on instead (same measure as the dead-end choice). */
void ssx3_AiPilotSectionLoaded(void)
{
    uint32_t base = ssx3_RiderObj(0), cur, n = MEM32(PATH_MGR_N), arr = MEM32(PATH_MGR_ARR), i, best = 0;
    float pos[3], la[3], vel[3], sp, along, d2, bestd = 1e30f;
    if (!base || ssx3_AiPilotForkThis(base) == 0 || !arr || n == 0 || n > 4096)
        return;
    cur = MEM32(base + 0xA78);
    pos[0] = MEMF(base + 0x180); pos[1] = MEMF(base + 0x184); pos[2] = MEMF(base + 0x188);
    if (cur) {
        path_project(cur, pos, &along, &d2);
        if (d2 < 3000.0f * 3000.0f)
            return;                               /* at its start gate after all */
    }
    vel[0] = MEMF(base + 0x250); vel[1] = MEMF(base + 0x254); vel[2] = MEMF(base + 0x258);
    sp = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    for (i = 0; i < 3; i++)
        la[i] = pos[i] + (sp > 1.0f ? vel[i] * (796.0f / sp) : 0.0f);
    for (i = 0; i < n; i++) {
        uint32_t p = arr + i * PATH_SIZE;
        float pa, pd2, pd2b;
        path_project(p, la, &pa, &pd2);
        if (pa >= path_len(p) - 200.0f || pd2 > 15000.0f * 15000.0f)
            continue;
        path_project(p, pos, &pa, &pd2b);
        if (pd2 + pd2b < bestd) {
            bestd = pd2 + pd2b;
            best = p;
        }
    }
    if (!best || best == cur)
        return;
    ST32(base + 0xA78, best);
    ST32(MEM32(base + 0xA7C) + 0x14, 0xFFFFFFFFu);
    s_sticky_path = 0;
    log_msg(LOG_INFO, "AIPILOT", "new section: path %u near the rider instead of the start-grid path %u "
            "(%.0f m away)", (best - arr) / PATH_SIZE, cur ? (cur - arr) / PATH_SIZE : 0, cur ? sqrtf(d2) / 100.0f : 0.0f);
}

/* From autonav's "aipilot" step: on from here (a route that must drive
 * menus in free ride first starts with RECOMP_AI_PILOT unset). */
void ssx3_AiPilotSet(int on)
{
    s_pilot = on ? 1 : 0;
    log_msg(LOG_INFO, "AIPILOT", "AI pilot %s", on ? "on" : "off");
}

void ssx3_AiRiderInput(uint32_t self, uint32_t rec, int is_ai)
{
    int i;
    uint32_t now;
    if (!is_ai) {
        uint32_t eax = g_eax, ecx = g_ecx, edx = g_edx;   /* the original's, for its caller */
        pilot(self, rec);
        g_eax = eax; g_ecx = ecx; g_edx = edx;
    } else if (s_pilot > 0 && s_done_at != g_ssx3_event_entries) {
        /* the computer riders' own records, for the comparison */
        uint32_t eax = g_eax, ecx = g_ecx, edx = g_edx, b = rider_base(self);
        int slot = rider_slot(b);
        if (slot > 0)
            stats_add(slot, rider_state(b), MEM32(rec));
        g_eax = eax; g_ecx = ecx; g_edx = edx;
    }
    if (s_trace < 0) {
        const char *e = getenv("RECOMP_AI_TRACE");
        s_trace = e && e[0] && e[0] != '0';
    }
    if (!s_trace)
        return;
    i = rider_slot(rider_base(self));
    if (i < 0)
        return;
    s_rec[i].or0 |= MEM32(rec);
    s_rec[i].last0 = MEM32(rec);
    s_rec[i].last1 = MEM32(rec + 4);
    s_rec[i].n++;
    now = xbox_TickCountMs();
    if (now - s_rec[i].last_ms >= 500) {
        uint32_t b = rider_base(self);
        log_msg(LOG_DEBUG, "AIREC", "r%d %s obj %08X: rec %08X %08X, bits seen %08X (%u frames), "
                "%.0f km/h, to go %.0f m, speed scale %.2f", i, is_ai ? "ai" : (s_pilot > 0 && i == 0 ? "aipilot" : "pad"),
                self, s_rec[i].last0, s_rec[i].last1,
                s_rec[i].or0, s_rec[i].n,
                0.036f * (float)sqrt((double)(MEMF(b + 0x250) * MEMF(b + 0x250) + MEMF(b + 0x254) * MEMF(b + 0x254))),
                MEMF(b + 0x530) / 100.0f, MEMF(b + 0x36C));
        s_rec[i].or0 = 0;
        s_rec[i].n = 0;
        s_rec[i].last_ms = now;
    }
}
