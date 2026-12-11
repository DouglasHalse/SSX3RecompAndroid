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

extern uint32_t ssx3_RiderObj(int i);             /* game_state.c */
extern uint32_t xbox_TickCountMs(void);

#define AIR_RIDERS 8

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

void ssx3_AiRiderInput(uint32_t self, uint32_t rec, int is_ai)
{
    int i;
    uint32_t now;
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
                "%.0f km/h, to go %.0f m", i, is_ai ? "ai" : "pad", self, s_rec[i].last0, s_rec[i].last1,
                s_rec[i].or0, s_rec[i].n,
                0.036f * (float)sqrt((double)(MEMF(b + 0x250) * MEMF(b + 0x250) + MEMF(b + 0x254) * MEMF(b + 0x254))),
                MEMF(b + 0x530) / 100.0f);
        s_rec[i].or0 = 0;
        s_rec[i].n = 0;
        s_rec[i].last_ms = now;
    }
}
