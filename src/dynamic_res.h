/*
 * dynamic_res.h -- dynamic resolution: the render height follows the frame
 * rate.
 *
 * Frames are measured in one-second windows of presented frames. When a
 * window's FPS is below target * 0.92 the render percentage drops at once by
 * sqrt(fps / target) (at least 5 points); when it stays at or above
 * target * 0.98 for the hold time it rises 5 points at a time, up to the
 * height the player chose (the maximum). A raise followed by a drop caps
 * raises at the previous level for 30 s so the resolution cannot oscillate.
 * Frames over 250 ms, unmeasurable frames (loading, menus, pauses) and the
 * 500 ms after a change are excluded from the measure.
 */
#ifndef SSX3_DYNAMIC_RES_H
#define SSX3_DYNAMIC_RES_H

#include <stdint.h>

typedef struct {
    int      enabled;
    double   target_fps;     /* the frame rate to hold, e.g. 60 */
    double   min_percent;    /* floor of the scaler, e.g. 40 */
    double   hold_ms;        /* how long the target must hold before a raise */
    uint32_t max_height;     /* the player's render height: the ceiling */
} Ssx3DynResConfig;

typedef struct {
    Ssx3DynResConfig cfg;
    double   percent;           /* current scale, 100 = max_height */
    uint32_t height;            /* the height in effect */
    int      started;           /* last_ms is set */
    double   last_ms;           /* previous presented frame */
    double   win_ms;            /* measured time in the open window */
    unsigned win_frames;
    double   settle_until_ms;   /* frames until here are not measured */
    double   fast_ms;           /* consecutive time at or above the raise threshold */
    double   raised_from;       /* percent before the last raise */
    int      raise_probe;       /* that raise has not met a window yet */
    double   ceil_percent;      /* raise cap after a raise immediately turned slow */
    double   ceil_until_ms;     /* ... until here */
} Ssx3DynRes;

#define SSX3_DYN_DROP_FRAC   0.92
#define SSX3_DYN_RAISE_FRAC  0.98
#define SSX3_DYN_MIN_STEP    5.0     /* percentage points */
#define SSX3_DYN_RAISE_STEP  5.0
#define SSX3_DYN_HITCH_MS    250.0
#define SSX3_DYN_SETTLE_MS   500.0
#define SSX3_DYN_WINDOW_MS   1000.0
#define SSX3_DYN_CEIL_MS     30000.0

void ssx3_DynResInit(Ssx3DynRes *d, const Ssx3DynResConfig *cfg);

/* The configuration from the environment: RECOMP_DYN_RES (0/1, default 0),
 * RECOMP_DYN_RES_TARGET (default 60), RECOMP_DYN_RES_MIN (40),
 * RECOMP_DYN_RES_HOLD (seconds, default 5). max_height is the height
 * RECOMP_RES chose. */
void ssx3_DynResInitFromEnv(Ssx3DynRes *d, uint32_t max_height);

/* One presented frame at now_ms (milliseconds, monotonic). measurable is 0
 * for loading, menus and pauses: those frames are not measured and the open
 * window is dropped. Returns the new render height when the decision moved
 * it, 0 otherwise. */
uint32_t ssx3_DynResFlip(Ssx3DynRes *d, double now_ms, int measurable);

/* The player chose a new render height: it becomes the maximum and the
 * scaler starts again from it. */
void ssx3_DynResSetMaxHeight(Ssx3DynRes *d, uint32_t max_height);

uint32_t ssx3_DynResHeight(const Ssx3DynRes *d);
double   ssx3_DynResPercent(const Ssx3DynRes *d);

#endif /* SSX3_DYNAMIC_RES_H */
