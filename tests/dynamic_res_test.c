/* tests/dynamic_res_test.c: the dynamic resolution decisions on synthetic
 * frame intervals. */
#include "../src/dynamic_res.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 0.01)

typedef struct {
    Ssx3DynRes d;
    double t;
} Rig;

static Ssx3DynResConfig make_cfg(int enabled, uint32_t max_height, double hold_s,
                                 double target)
{
    Ssx3DynResConfig c;
    c.enabled = enabled;
    c.target_fps = target;
    c.min_percent = 40.0;
    c.hold_ms = hold_s * 1000.0;
    c.max_height = max_height;
    return c;
}

static void rig_init(Rig *r, const Ssx3DynResConfig *c)
{
    memset(r, 0, sizeof *r);
    r->t = 1000.0;
    ssx3_DynResInit(&r->d, c);
    /* The first presented frame only starts the clock. */
    CHECK(ssx3_DynResFlip(&r->d, r->t, 1) == 0);
}

/* Feed frames at `fps` for `ms`, returning the last height change and, in
 * *changes, how many changes happened. */
static uint32_t run(Rig *r, double fps, double ms, int measurable, int *changes)
{
    double dt = 1000.0 / fps, end = r->t + ms;
    uint32_t last = 0, h;

    if (changes)
        *changes = 0;
    while (r->t + dt <= end + 1e-9) {
        r->t += dt;
        h = ssx3_DynResFlip(&r->d, r->t, measurable);
        if (h) {
            last = h;
            if (changes)
                (*changes)++;
        }
    }
    return last;
}

/* Feed frames at `fps` until a height change or `max_frames`. */
static uint32_t until_change(Rig *r, double fps, int max_frames, int measurable,
                             int *frames)
{
    double dt = 1000.0 / fps;
    int i;

    for (i = 0; i < max_frames; i++) {
        uint32_t h;
        r->t += dt;
        h = ssx3_DynResFlip(&r->d, r->t, measurable);
        if (h) {
            if (frames)
                *frames = i + 1;
            return h;
        }
    }
    if (frames)
        *frames = max_frames;
    return 0;
}

int main(void)
{
    Rig r;
    Ssx3DynResConfig c;
    uint32_t h;
    int n, frames;

    /* Off: nothing ever moves. */
    c = make_cfg(0, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(run(&r, 30.0, 3000.0, 1, &n) == 0 && n == 0);
    CHECK(ssx3_DynResHeight(&r.d) == 1080);

    /* A steady target rate neither drops nor raises; at 100% there is no
     * raise to make. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(ssx3_DynResHeight(&r.d) == 1080);
    CHECK(run(&r, 60.0, 8000.0, 1, &n) == 0 && n == 0);
    CHECK(ssx3_DynResHeight(&r.d) == 1080);
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 100.0));

    /* 45 FPS: drop by 1 - sqrt(45/60) = 13.4 points (>= the 5 point step). */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    h = until_change(&r, 45.0, 400, 1, &frames);
    CHECK(h == 935);                        /* 1080 * 0.866025 = 935.31 */
    CHECK(frames >= 40 && frames <= 50);    /* about a one-second window */
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 86.6025));

    /* Below target but above target*0.92 (55.2): no decision either way. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(run(&r, 56.0, 6000.0, 1, &n) == 0 && n == 0);

    /* Minimum drop step: at 55 FPS the formula asks for 4.3 points, the
     * step is still 5. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    h = until_change(&r, 55.0, 400, 1, NULL);
    CHECK(h == 1026);                       /* 1080 * 0.95 */
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 95.0));

    /* The floor: min 40% of 1080 is 432, clamped to the renderer's 480. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    h = until_change(&r, 5.0, 200, 1, NULL);
    CHECK(h == 480);
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 40.0));
    CHECK(until_change(&r, 5.0, 400, 1, NULL) == 0);   /* at the floor */
    CHECK(ssx3_DynResHeight(&r.d) == 480);

    /* Hold before raising: after a drop, the 500 ms settle plus 5 s at 60 FPS
     * (30 + 300 frames) is what a raise takes, and it raises 5 points. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(until_change(&r, 45.0, 400, 1, NULL) == 935);
    h = until_change(&r, 60.0, 600, 1, &frames);
    CHECK(h == 989);                        /* 1080 * (86.6025 + 5) / 100 */
    CHECK(frames >= 300 && frames <= 400);  /* settle + hold at 60 FPS */
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 91.6025));

    /* Oscillation guard: a raise followed by a slow window caps raises at
     * the pre-raise level for 30 s; after that they resume. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(until_change(&r, 45.0, 400, 1, NULL) == 935);
    CHECK(until_change(&r, 60.0, 600, 1, NULL) == 989);   /* raise: probe armed */
    h = until_change(&r, 45.0, 400, 1, NULL);              /* slow right after */
    CHECK(h == 857);                        /* 1080 * (91.6025 - 12.27) / 100 */
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 79.3301));
    /* Raises now climb no higher than the pre-raise 86.6025%. */
    (void)run(&r, 60.0, 15000.0, 1, &n);
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 86.6025));
    CHECK(ssx3_DynResHeight(&r.d) == 935);
    /* 30 s after the failed raise the ceiling lifts and the rest comes back,
     * 5 points per hold again. */
    (void)run(&r, 60.0, 30000.0, 1, &n);
    CHECK(ssx3_DynResHeight(&r.d) == 1080);
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 100.0));

    /* Frames over 250 ms are load hitches, not slow rendering: excluded from
     * the window, and they do not trigger a drop. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(run(&r, 60.0, 500.0, 1, &n) == 0 && n == 0);
    r.t += 400.0;
    CHECK(ssx3_DynResFlip(&r.d, r.t, 1) == 0);
    CHECK(run(&r, 60.0, 600.0, 1, &n) == 0 && n == 0);
    CHECK(ssx3_DynResHeight(&r.d) == 1080);
    h = until_change(&r, 45.0, 400, 1, NULL);
    CHECK(h != 0 && ssx3_DynResHeight(&r.d) < 1080);      /* still measuring */

    /* Unmeasurable frames (loading, menus, pauses) are ignored and restart
     * the hold streak. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(until_change(&r, 45.0, 400, 1, NULL) == 935);
    CHECK(run(&r, 60.0, 4000.0, 1, &n) == 0 && n == 0);
    CHECK(run(&r, 30.0, 1000.0, 0, &n) == 0 && n == 0);
    CHECK(run(&r, 60.0, 4000.0, 1, &n) == 0 && n == 0);
    CHECK(until_change(&r, 60.0, 300, 1, NULL) == 989);   /* hold restarts from zero */

    /* Menu-only frames never cause a drop. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(run(&r, 20.0, 5000.0, 0, &n) == 0 && n == 0);
    CHECK(ssx3_DynResHeight(&r.d) == 1080);

    /* The 500 ms after a change are excluded: slow frames right after a
     * drop do not stack a second drop. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(until_change(&r, 45.0, 400, 1, NULL) == 935);
    CHECK(run(&r, 30.0, 400.0, 1, &n) == 0 && n == 0);
    CHECK(ssx3_DynResHeight(&r.d) == 935);
    CHECK(until_change(&r, 30.0, 400, 1, NULL) != 0);     /* measuring again */

    /* A new maximum (the player's resolution setting) resets the scaler to
     * 100% at the new height. */
    c = make_cfg(1, 1080, 5.0, 60.0);
    rig_init(&r, &c);
    CHECK(until_change(&r, 45.0, 400, 1, NULL) == 935);
    ssx3_DynResSetMaxHeight(&r.d, 720);
    CHECK(ssx3_DynResHeight(&r.d) == 720);
    CHECK(NEAR(ssx3_DynResPercent(&r.d), 100.0));
    CHECK(until_change(&r, 45.0, 400, 1, NULL) == 624);   /* 720 * 0.866025 */

    /* A 30 FPS target: 30 FPS holds, 24 FPS drops by 1 - sqrt(24/30). */
    c = make_cfg(1, 1080, 5.0, 30.0);
    rig_init(&r, &c);
    CHECK(run(&r, 30.0, 8000.0, 1, &n) == 0 && n == 0);
    h = until_change(&r, 24.0, 400, 1, NULL);
    CHECK(h == 966);                        /* 1080 * 0.894427 = 965.98 */

    if (fails) {
        fprintf(stderr, "%d check(s) failed\n", fails);
        return 1;
    }
    puts("dynamic_res_test: ok");
    return 0;
}
