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
