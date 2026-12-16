/* HD texture path (src/vk/vkr_hdtex.c).
 * hdtex_hash is the per-texture fingerprint every newly decoded texture gets
 * (vkr_backend.c calls hdtex_key); hdtex_preload is the background load of the
 * whole replacement pack and shows its memory in the peak working set. */
#include "bench.h"
#include "../src/vk/vkr_hdtex.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HASH_W 512
#define HASH_H 512
#define HASH_TEXTURES 256

int bench_hdtex_hash(const char *work_dir)
{
    size_t n = (size_t)HASH_W * (size_t)HASH_H;
    uint32_t *px;
    uint64_t acc = 0;
    double t0, ms, mib;
    int i;

    (void)work_dir;
    px = (uint32_t *)malloc(n * sizeof *px);
    if (!px)
        return bench_error("hdtex_hash", "out of memory");
    for (size_t i = 0; i < n; i++)
        px[i] = (uint32_t)(i * 2654435761u + 1u);
    t0 = bench_now_ms();
    for (i = 0; i < HASH_TEXTURES; i++) {
        px[(size_t)i % 64] ^= (uint32_t)(i + 1);
        acc ^= hdtex_key(px, HASH_W, HASH_H);
    }
    ms = bench_now_ms() - t0;
    free(px);
    mib = (double)HASH_TEXTURES * (double)HASH_W * (double)HASH_H * 4.0 / (1024.0 * 1024.0);
    bench_report("hdtex_hash", ms,
                 "textures=%d size=%dx%d mib=%.0f mib_per_s=%.1f check=%016llx",
                 HASH_TEXTURES, HASH_W, HASH_H, mib,
                 ms > 0 ? mib * 1000.0 / ms : 0.0, (unsigned long long)acc);
    return 0;
}

int bench_hdtex_preload(const char *work_dir)
{
    char *pack = NULL, *map = NULL;
    char line[600];
    FILE *f;
    unsigned long long first_key = 0, last_key = 0;
    int count = 0, ok, g1, g2;
    double t0, ms;
    VkrTex *tex = NULL;
    size_t n;

    n = strlen(work_dir) + strlen(BENCH_HDTEX_DIR) + 2;
    pack = (char *)malloc(n);
    if (!pack)
        return bench_error("hdtex_preload", "out of memory");
    snprintf(pack, n, "%s/%s", work_dir, BENCH_HDTEX_DIR);

    n = strlen(pack) + strlen(BENCH_HDTEX_MAP) + 2;
    map = (char *)malloc(n);
    if (!map) {
        free(pack);
        return bench_error("hdtex_preload", "out of memory");
    }
    snprintf(map, n, "%s/%s", pack, BENCH_HDTEX_MAP);

    if (!(f = fopen(map, "r"))) {
        free(pack);
        free(map);
        return bench_error("hdtex_preload", "cannot open %s (run bench/run.py first)", map);
    }
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || !*p)
            continue;
        {
            unsigned long long key = strtoull(p, NULL, 16);
            if (!key)
                continue;
            if (!count)
                first_key = key;
            last_key = key;
            count++;
        }
    }
    fclose(f);
    free(map);
    if (!count) {
        free(pack);
        return bench_error("hdtex_preload", "empty pack map");
    }

#ifdef _WIN32
    _putenv_s("RECOMP_HDTEX", pack);
    _putenv_s("RECOMP_TEX_DUMP", "");
    _putenv_s("RECOMP_HDTEX_PRELOAD", "");
#else
    setenv("RECOMP_HDTEX", pack, 1);
    unsetenv("RECOMP_TEX_DUMP");
    unsetenv("RECOMP_HDTEX_PRELOAD");
#endif
    free(pack);

    t0 = bench_now_ms();
    ok = hdtex_preload_wait(600000);
    ms = bench_now_ms() - t0;
    if (!ok)
        return bench_error("hdtex_preload", "preload timed out");

    /* The first and last entries must now be mapped and loadable. */
    g1 = hdtex_get(NULL, first_key, 0x1111u, &tex);
    g2 = hdtex_get(NULL, last_key, 0x2222u, &tex);
    if (g1 != 1 || g2 != 1)
        return bench_error("hdtex_preload", "get returned %d and %d", g1, g2);
    bench_report("hdtex_preload", ms, "textures=%d first_get=%d last_get=%d",
                 count, g1, g2);
    return 0;
}
