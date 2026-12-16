/* Link stubs for the host benchmarks: the production sources are linked
 * without the renderer, log, game state or toolkit they normally talk to. */
#include "../src/log.h"
#include "../src/vk/vkr.h"
#include "bench.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

void log_msg(int level, const char *cat, const char *fmt, ...)
{
    (void)level;
    (void)cat;
    (void)fmt;
}

int vkr_has_bc7(VkrContext *c)
{
    (void)c;
    return 1;
}

VkrTex *vkr_tex_create_bc7(VkrContext *c, uint64_t key, uint32_t w, uint32_t h,
                           uint32_t mips, const void *data, size_t size, uint32_t flags)
{
    (void)c; (void)key; (void)w; (void)h; (void)mips; (void)data; (void)size; (void)flags;
    return (VkrTex *)(uintptr_t)1;
}

/* The texture pack lookup (kernel_mods.c in the toolkit): no asset mods. */
int xbox_mods_count(void) { return 0; }
const char *xbox_mods_dir(void) { return ""; }
const char *xbox_mods_name(int i) { (void)i; return ""; }

/* src/perf.c's host hooks. The tick advances 1 ms per call so the accounting
 * path is the same whatever the host clock offers. */
uint32_t xbox_TickCountMs(void)
{
    static uint32_t t;
    return ++t;
}

double log_uptime(void)
{
    return (double)xbox_TickCountMs() / 1000.0;
}

int ssx3_PlayerPos(float out[3])
{
    (void)out;
    return 0;
}

void ssx3_WhereNow(char *out, size_t n)
{
    if (n)
        out[0] = 0;
}

const char *ssx3_ScreenNow(void) { return ""; }
int ssx3_InGameNow(void) { return 0; }

double g_vkr_wait_ms;
unsigned g_vkr_tex_made;
