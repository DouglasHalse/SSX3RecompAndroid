/* Port-drawn overlay text (src/ui_font.c), in the layout and sizes the
 * in-game OPTIONS screen draws at 2560x1440 (src/in_game_menu.c layout_of:
 * ts = h / 180). One "frame" is the title, the visible setting rows (label and
 * value), the row's help line and the key hint, over a full-resolution frame. */
#include "bench.h"
#include "../src/ui_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UI_W 2560
#define UI_H 1440
#define UI_FRAMES 120

typedef struct {
    const char *label;
    const char *value;
} Row;

static const Row k_rows[] = {
    {"RESOLUTION", "AUTO"},
    {"SCREEN ASPECT", "AUTO"},
    {"ANTIALIASING", "4X"},
    {"ANISOTROPIC FILTERING", "16X"},
    {"DRAW DISTANCE", "FAR"},
    {"SHADOW QUALITY", "512 X 512"},
    {"TEXTURES", "HD PACK"},
    {"CRT FILTER", "OFF"},
    {"MOTION BLUR", "OFF"},
};

int bench_ui_text(const char *work_dir)
{
    uint32_t *px;
    size_t n = (size_t)UI_W * (size_t)UI_H;
    double t0, ms;
    int frame, i;

    (void)work_dir;
    px = (uint32_t *)malloc(n * sizeof *px);
    if (!px)
        return bench_error("ui_text", "out of memory");
    for (size_t k = 0; k < n; k++) {
        unsigned g = (unsigned)((k * 2654435761u) >> 24);
        px[k] = (g << 16) | ((g ^ 0x5Au) << 8) | (g ^ 0xA5u);
    }

    t0 = bench_now_ms();
    for (frame = 0; frame < UI_FRAMES; frame++) {
        const int ts = UI_H / 180;            /* 8 */
        const int label_size = 6 * ts;        /* 48 */
        const int big_size = 6 * (ts + ts / 2); /* 72 */
        const int small_size = 6 * (ts > 3 ? ts / 2 : 2); /* 24 */
        int x0 = (int)(UI_W * 0.055f);
        int pad = 3 * ts;
        int list_top = (int)(UI_H * 0.075f) + (7 * ts) * 2 + pad * 2;
        int row_h = (7 * ts) * 2;
        int y = list_top;

        ui_text(px, UI_W, UI_H, x0 + pad + pad / 2, (int)(UI_H * 0.075f) + pad / 2,
                big_size, "OPTIONS", 0x0E0F12u, 255);
        ui_text(px, UI_W, UI_H, x0 + pad, (int)(UI_H * 0.075f) + pad, label_size,
                "SSX 3", 0x9AA2AEu, 255);
        for (i = 0; i < (int)(sizeof k_rows / sizeof k_rows[0]); i++, y += row_h) {
            int lx = x0 + pad * 2 + (ts * 3) / 2;
            int vw = ui_text_w(label_size, k_rows[i].value);
            int vx = UI_W - x0 - pad * 3 - vw - 2 * ts;
            int ty = y + (row_h - 7 * ts) / 2;
            ui_text(px, UI_W, UI_H, lx, ty, label_size, k_rows[i].label, 0xF4F4F4u, 255);
            ui_text(px, UI_W, UI_H, vx, ty, label_size, k_rows[i].value, 0x9AA2AEu, 255);
            if (i == 0) {
                int lx2 = lx + ui_text_w(label_size, k_rows[i].label) + pad;
                ui_text(px, UI_W, UI_H, lx2, ty, label_size, "<", 0x0E0F12u, 255);
                ui_text(px, UI_W, UI_H, vx + vw + ts / 2, ty, label_size, ">", 0x0E0F12u, 255);
            }
        }
        ui_text(px, UI_W, UI_H, x0 + pad * 2, UI_H - (int)(UI_H * 0.075f) - pad * 2 - 7 * small_size,
                small_size, "Multisampling: smooths polygon edges, costs fill rate.",
                0x9AA2AEu, 255);
        ui_text(px, UI_W, UI_H, x0 + pad * 2, UI_H - (int)(UI_H * 0.075f) - pad - 7 * small_size,
                small_size, "UP/DOWN SELECT   LEFT/RIGHT CHANGE   F10 OR ESC CLOSE",
                0x9AA2AEu, 255);
    }
    ms = bench_now_ms() - t0;
    free(px);
    bench_report("ui_text", ms, "frames=%d size=%dx%d ms_per_frame=%.4f",
                 UI_FRAMES, UI_W, UI_H, ms / (double)UI_FRAMES);
    return 0;
}
