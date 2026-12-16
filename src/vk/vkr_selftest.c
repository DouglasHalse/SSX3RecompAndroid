/* Draws two overlapping triangles with depth and writes selftest.bmp.
 * Usage: vkr_selftest [out.bmp] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vkr.h"
#include "vkr_compat.h"

/* The legacy path has no vkCmdPipelineBarrier2, so the masks it passes have to
 * mean the same thing in 1.x terms. A wrong entry here is a missing wait. */
static int compat_selftest(void)
{
    struct { VkPipelineStageFlags2 s2; VkPipelineStageFlags s1; } st[] = {
        { VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,          VK_PIPELINE_STAGE_ALL_COMMANDS_BIT },
        { VK_PIPELINE_STAGE_2_TRANSFER_BIT,              VK_PIPELINE_STAGE_TRANSFER_BIT },
        { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
          VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT },
        { VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT },
        { VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,  VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT },
        { VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,   VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT },
    };
    struct { VkAccessFlags2 a2; VkAccessFlags a1; } ac[] = {
        { VK_ACCESS_2_MEMORY_READ_BIT,  VK_ACCESS_MEMORY_READ_BIT },
        { VK_ACCESS_2_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_WRITE_BIT },
        { VK_ACCESS_2_TRANSFER_READ_BIT,  VK_ACCESS_TRANSFER_READ_BIT },
        { VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT },
        { VK_ACCESS_2_SHADER_READ_BIT,    VK_ACCESS_SHADER_READ_BIT },
        { VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT,  VK_ACCESS_COLOR_ATTACHMENT_READ_BIT },
        { VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT },
        { VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
          VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT },
        { VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
          VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT },
    };
    int bad = 0, i;

    for (i = 0; i < (int)(sizeof st / sizeof st[0]); i++)
        if (vkr_stage1(st[i].s2) != st[i].s1) {
            fprintf(stderr, "[SELFTEST] stage %llx -> %x, want %x\n",
                    (unsigned long long)st[i].s2, (unsigned)vkr_stage1(st[i].s2),
                    (unsigned)st[i].s1);
            bad++;
        }
    for (i = 0; i < (int)(sizeof ac / sizeof ac[0]); i++)
        if (vkr_access1(ac[i].a2) != ac[i].a1) {
            fprintf(stderr, "[SELFTEST] access %llx -> %x, want %x\n",
                    (unsigned long long)ac[i].a2, (unsigned)vkr_access1(ac[i].a2),
                    (unsigned)ac[i].a1);
            bad++;
        }
    {
        /* Render-path choice: Adreno takes the cached render passes on a 1.3
         * device, other vendors keep dynamic rendering, and RECOMP_VK_LEGACY
         * overrides the device rules in both directions. */
        struct { unsigned api; int dyn, sync, vendor; const char *ov; int want; } lp[] = {
            {VK_API_VERSION_1_3, 1, 1, 0x10DEu, NULL, 0},    /* desktop 1.3 */
            {VK_API_VERSION_1_3, 1, 1, 0x5143u, NULL, 1},    /* Adreno 1.3: render passes */
            {VK_API_VERSION_1_3, 1, 1, 0x13B5u, NULL, 0},    /* Mali 1.3: dynamic rendering */
            {VK_API_VERSION_1_1, 1, 1, 0x5143u, NULL, 1},    /* Vulkan 1.1 */
            {VK_API_VERSION_1_3, 0, 1, 0x10DEu, NULL, 1},    /* no dynamic rendering */
            {VK_API_VERSION_1_3, 1, 0, 0x10DEu, NULL, 1},    /* no synchronization2 */
            {VK_API_VERSION_1_3, 1, 1, 0x5143u, "0", 0},
            {VK_API_VERSION_1_3, 1, 1, 0x5143u, "1", 1},
            {VK_API_VERSION_1_3, 1, 1, 0x10DEu, "1", 1},
        };
        for (i = 0; i < (int)(sizeof lp / sizeof lp[0]); i++)
            if (vkr_use_legacy_path(lp[i].api, lp[i].dyn, lp[i].sync, lp[i].vendor, lp[i].ov)
                    != lp[i].want) {
                fprintf(stderr, "[SELFTEST] legacy path (api %x dyn %d sync %d vendor %04x ov %s) = %d, want %d\n",
                        lp[i].api, lp[i].dyn, lp[i].sync, lp[i].vendor,
                        lp[i].ov ? lp[i].ov : "-",
                        vkr_use_legacy_path(lp[i].api, lp[i].dyn, lp[i].sync, lp[i].vendor, lp[i].ov),
                        lp[i].want);
                bad++;
            }
    }
    if (!bad)
        fprintf(stderr, "[SELFTEST] compat ok\n");
    return bad;
}

#define W 640
#define H 480

static VkrVertex vtx(float x, float y, float z, float w, float r, float g, float b)
{
    VkrVertex v;
    memset(&v, 0, sizeof v);
    v.pos[0] = x; v.pos[1] = y; v.pos[2] = z; v.pos[3] = w;
    v.d0[0] = r; v.d0[1] = g; v.d0[2] = b; v.d0[3] = 1.0f;
    return v;
}

/* Draws that switch the texture tuple, the depth state and the stencil state
 * every draw; returns how many were issued. */
static int draw_run(VkrContext *c, VkrTex **tx, int n, int seed, float zm)
{
    int k;

    if (!tx[0] || !tx[1] || !tx[2])
        return 0;
    for (k = 0; k < n; k++) {
        VkrDrawState s;
        VkrVertex q[3];
        uint32_t qi[3] = {0, 1, 2};
        float x = 30.0f + (float)((k * 37 + seed * 11) % 430);
        float y = 30.0f + (float)((k * 53 + seed * 7) % 330);
        float z = (float)((k * 29 + seed * 13) % 200) * (zm / 256.0f);
        int v = k & 3;

        memset(&s, 0, sizeof s);
        s.write_mask = 0xF;
        s.depth_test = v != 2;
        s.depth_write = v == 0 || v == 3;
        s.depth_func = 0x203;
        s.stencil_test = v == 3;
        s.stencil_func = 0x207;             /* ALWAYS: only the op matters */
        s.stencil_ref = (uint32_t)k & 0xFFu;
        s.stencil_read_mask = 0xFFu;
        s.stencil_write_mask = 0xFFu;
        s.stencil_fail = 0x1E01u;           /* REPLACE */
        s.stencil_zfail = 0x1E01u;
        s.stencil_zpass = 0x1E01u;
        s.tex[0] = tx[k % 3];
        q[0] = vtx(x, y, z, 1, 1, 0.5f, 0.25f);
        q[1] = vtx(x + 90.0f, y, z, 1, 0.25f, 1, 0.5f);
        q[2] = vtx(x, y + 90.0f, z, 1, 0.5f, 0.25f, 1);
        vkr_draw(c, q, 3, qi, 3, &s);
    }
    return n;
}

int main(int argc, char **argv)
{
    static uint8_t px[W * H * 4];
    const float clear[4] = {0.1f, 0.1f, 0.2f, 1.0f};
    /* Far triangle (z 0.8 of range) drawn last must lose to the near one. */
    const float zm = 16777215.0f;
    VkrVertex v[6] = {
        vtx(100, 80, 0.2f * zm, 1, 1, 0, 0), vtx(500, 120, 0.2f * zm, 1, 0, 1, 0),
        vtx(300, 420, 0.2f * zm, 1, 0, 0, 1),
        vtx(200, 60, 0.8f * zm, 1, 1, 1, 0), vtx(560, 300, 0.8f * zm, 1, 1, 1, 0),
        vtx(120, 440, 0.8f * zm, 1, 1, 1, 0),
    };
    const uint32_t idx[6] = {0, 1, 2, 3, 4, 5};
    VkrContext *c = vkr_create();
    FILE *f;
    uint8_t hdr[54] = {'B', 'M'};
    uint32_t sz = 54 + W * H * 4, off = 54, i;
    int y;

    if (compat_selftest())
        return 1;
    if (!c) return 1;
    printf("[SELFTEST] render height %u\n", vkr_render_height(c));
    if (!vkr_set_target(c, W, H, zm)) return 1;
    vkr_clear(c, clear, 1, 1.0f);
    {
        /* Four 16 MB textures in one frame overfill the 32 MB upload buffer, as a
         * texture pack does at a race start: none may fail, nor the draw after. */
        uint32_t *big = calloc((size_t)2048 * 2048, 4);
        int k, ok = big != NULL;
        for (k = 0; k < 4 && ok; k++)
            ok = vkr_tex_create(c, 0xB16000ull + k, 2048, 2048, big) != NULL;
        free(big);
        VkrDrawState st;
        memset(&st, 0, sizeof st);
        st.depth_test = st.depth_write = 1; st.depth_func = 0x203; st.write_mask = 0xF;
        ok = ok && vkr_draw(c, v, 6, idx, 6, &st);
        printf("upload buffer overflow: %s\n", ok ? "ok" : "FAIL (a texture or the draw was dropped)");
        if (!ok) return 2;
    }
    if (!vkr_read_back(c, px)) return 1;
    /* Frames of draws that switch the texture tuple, the depth state and the
     * stencil state: the descriptor-set and baked-state fallbacks only diverge
     * from the fast path over a run, not over one draw. The second run reuses
     * the slot's sets, a purge drops every view they name, and the third run
     * draws with new ones. */
    {
        static const uint32_t texels[3][4] = {
            {0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u},
            {0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u},
            {0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu},
        };
        VkrTex *tx[3];
        int n = 0;

        tx[0] = vkr_tex_create(c, 0x5100ull, 2, 2, texels[0]);
        tx[1] = vkr_tex_create(c, 0x5200ull, 2, 2, texels[1]);
        tx[2] = vkr_tex_create(c, 0x5300ull, 2, 2, texels[2]);
        n += draw_run(c, tx, 240, 0, zm);
        if (!vkr_read_back(c, px)) return 1;
        n += draw_run(c, tx, 240, 1, zm);
        if (!vkr_read_back(c, px)) return 1;
        vkr_tex_purge(c);
        if (!vkr_read_back(c, px)) return 1;
        tx[0] = vkr_tex_create(c, 0x6100ull, 2, 2, texels[1]);
        tx[1] = vkr_tex_create(c, 0x6200ull, 2, 2, texels[2]);
        tx[2] = vkr_tex_create(c, 0x6300ull, 2, 2, texels[0]);
        n += draw_run(c, tx, 120, 2, zm);
        if (!vkr_read_back(c, px)) return 1;
        printf("[SELFTEST] %d extra draws over four frames\n", n);
    }

    memcpy(hdr + 2, &sz, 4); memcpy(hdr + 10, &off, 4);
    i = 40; memcpy(hdr + 14, &i, 4);
    i = W; memcpy(hdr + 18, &i, 4);
    i = (uint32_t)-H; memcpy(hdr + 22, &i, 4);          /* top-down */
    hdr[26] = 1; hdr[28] = 32;
    f = fopen(argc > 1 ? argv[1] : "selftest.bmp", "wb");
    if (!f) return 1;
    fwrite(hdr, 1, 54, f);
    for (y = 0; y < H; y++)
        fwrite(px + (size_t)y * W * 4, 1, W * 4, f);
    fclose(f);
    printf("pixel(300,200) = %02x%02x%02x (expect red-ish, near tri wins)\n",
           px[(200 * W + 300) * 4 + 2], px[(200 * W + 300) * 4 + 1], px[(200 * W + 300) * 4]);
    printf("pixel(520,290) = %02x%02x%02x (expect yellow, far tri only)\n",
           px[(290 * W + 520) * 4 + 2], px[(290 * W + 520) * 4 + 1], px[(290 * W + 520) * 4]);
    vkr_destroy(c);
    return 0;
}
