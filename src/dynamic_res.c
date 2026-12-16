/* dynamic_res.c -- the dynamic resolution scaler (see dynamic_res.h). */
#include "dynamic_res.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t height_for(const Ssx3DynRes *d, double pct)
{
    double h = (double)d->cfg.max_height * pct / 100.0;

    if (h < 480.0)
        h = 480.0;                      /* the renderer's own floor: 1x of 480 */
    if (h > (double)d->cfg.max_height)
        h = (double)d->cfg.max_height;
    return (uint32_t)(h + 0.5);
}

void ssx3_DynResInit(Ssx3DynRes *d, const Ssx3DynResConfig *cfg)
{
    memset(d, 0, sizeof *d);
    d->cfg = *cfg;
    if (d->cfg.target_fps < 1.0)
        d->cfg.target_fps = 60.0;
    if (d->cfg.min_percent < 1.0)
        d->cfg.min_percent = 1.0;
    if (d->cfg.min_percent > 100.0)
        d->cfg.min_percent = 100.0;
    if (d->cfg.hold_ms < 0.0)
        d->cfg.hold_ms = 0.0;
    if (d->cfg.max_height < 480)
        d->cfg.max_height = 480;
    d->percent = 100.0;
    d->height = d->cfg.max_height;
}

static double env_double(const char *key, double dflt)
{
    const char *e = getenv(key);
    return e && *e ? atof(e) : dflt;
}

void ssx3_DynResInitFromEnv(Ssx3DynRes *d, uint32_t max_height)
{
    Ssx3DynResConfig c;
    const char *e = getenv("RECOMP_DYN_RES");

    c.enabled = e && *e && e[0] != '0';
    c.target_fps = env_double("RECOMP_DYN_RES_TARGET", 60.0);
    c.min_percent = env_double("RECOMP_DYN_RES_MIN", 40.0);
    c.hold_ms = env_double("RECOMP_DYN_RES_HOLD", 5.0) * 1000.0;
    c.max_height = max_height;
    ssx3_DynResInit(d, &c);
}

/* Apply a new percentage: returns the height to rebuild the target at, or 0
 * when the rounded height did not move. */
static uint32_t apply_percent(Ssx3DynRes *d, double now_ms, double pct,
                              double fps, const char *why)
{
    uint32_t old = d->height, h;

    if (pct < d->cfg.min_percent)
        pct = d->cfg.min_percent;
    if (pct > 100.0)
        pct = 100.0;
    d->percent = pct;
    d->settle_until_ms = now_ms + SSX3_DYN_SETTLE_MS;
    d->win_ms = 0.0;
    d->win_frames = 0;
    h = height_for(d, pct);
    if (h == old)
        return 0;
    d->height = h;
    fprintf(stderr, "[DYN] %s: %.1f FPS (target %.0f), %u -> %u lines (%.1f%%)\n",
            why, fps, d->cfg.target_fps, old, h, pct);
    return h;
}

uint32_t ssx3_DynResFlip(Ssx3DynRes *d, double now_ms, int measurable)
{
    double dt, wms, fps;
    unsigned wframes;

    if (!d || !d->cfg.enabled)
        return 0;
    if (!d->started) {
        d->started = 1;
        d->last_ms = now_ms;
        return 0;
    }
    dt = now_ms - d->last_ms;
    d->last_ms = now_ms;
    if (!measurable || dt <= 0.0) {
        /* Menus, loading, pauses: the window does not span them and the
         * raise hold starts over. */
        d->win_ms = 0.0;
        d->win_frames = 0;
        d->fast_ms = 0.0;
        return 0;
    }
    if (now_ms < d->settle_until_ms) {
        d->win_ms = 0.0;
        d->win_frames = 0;
        return 0;
    }
    if (dt > SSX3_DYN_HITCH_MS)
        return 0;                       /* a load hitch: not part of the measure */
    d->win_frames++;
    d->win_ms += dt;
    if (d->win_ms < SSX3_DYN_WINDOW_MS)
        return 0;
    wframes = d->win_frames;
    wms = d->win_ms;
    d->win_ms = 0.0;
    d->win_frames = 0;
    fps = (double)wframes * 1000.0 / wms;

    if (fps < d->cfg.target_fps * SSX3_DYN_DROP_FRAC) {
        double cur = d->percent, drop, want;

        d->fast_ms = 0.0;
        if (d->raise_probe) {
            /* The raise is what made the window slow: keep raises at the
             * level it came from for 30 s. */
            d->ceil_percent = d->raised_from;
            d->ceil_until_ms = now_ms + SSX3_DYN_CEIL_MS;
            d->raise_probe = 0;
        }
        drop = cur * (1.0 - sqrt(fps / d->cfg.target_fps));
        if (drop < SSX3_DYN_MIN_STEP)
            drop = SSX3_DYN_MIN_STEP;
        want = cur - drop;
        if (want < d->cfg.min_percent)
            want = d->cfg.min_percent;
        if (want >= cur)
            return 0;                   /* at the floor already */
        return apply_percent(d, now_ms, want, fps, "drop");
    }
    if (fps >= d->cfg.target_fps * SSX3_DYN_RAISE_FRAC) {
        double cap = 100.0;

        d->raise_probe = 0;             /* the raise did not turn it slow */
        if (now_ms < d->ceil_until_ms && d->ceil_percent < cap)
            cap = d->ceil_percent;
        d->fast_ms += wms;
        if (d->fast_ms >= d->cfg.hold_ms && d->percent < cap - 1e-9) {
            double want = d->percent + SSX3_DYN_RAISE_STEP;
            if (want > cap)
                want = cap;
            d->raised_from = d->percent;
            d->raise_probe = 1;
            d->fast_ms = 0.0;
            return apply_percent(d, now_ms, want, fps, "raise");
        }
        if (d->percent >= cap - 1e-9 && d->fast_ms > d->cfg.hold_ms)
            d->fast_ms = d->cfg.hold_ms;
        return 0;
    }
    /* Between the two thresholds: no change, and the hold streak breaks. */
    d->raise_probe = 0;
    d->fast_ms = 0.0;
    return 0;
}

void ssx3_DynResSetMaxHeight(Ssx3DynRes *d, uint32_t max_height)
{
    if (!d)
        return;
    if (max_height < 480)
        max_height = 480;
    d->cfg.max_height = max_height;
    d->percent = 100.0;
    d->height = max_height;
    d->win_ms = 0.0;
    d->win_frames = 0;
    d->fast_ms = 0.0;
    d->raise_probe = 0;
    d->ceil_percent = 0.0;
    d->ceil_until_ms = 0.0;
    d->settle_until_ms = 0.0;
}

uint32_t ssx3_DynResHeight(const Ssx3DynRes *d)
{
    return d ? d->height : 0;
}

double ssx3_DynResPercent(const Ssx3DynRes *d)
{
    return d ? d->percent : 0.0;
}
