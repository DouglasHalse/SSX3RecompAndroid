/* vkr_pipekeys.c -- the pipeline-key preload list file (see vkr_pipekeys.h). */
#include "vkr_pipekeys.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define REC_BYTES (VKR_PIPEKEY_WORDS * 4)
#define HDR_BYTES 16

static const char k_magic[8] = {'S', 'S', 'X', '3', 'P', 'K', 'L', 'S'};

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16
         | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void wr_header(uint8_t *h)
{
    memcpy(h, k_magic, 8);
    wr32(h + 8, VKR_PIPEKEY_VERSION);
    wr32(h + 12, (uint32_t)VKR_PIPEKEY_WORDS);
}

int vkr_pipekey_load(const char *path, uint32_t **out)
{
    uint8_t hdr[HDR_BYTES], rec[REC_BYTES];
    uint32_t *keys, n;
    long size;
    FILE *f;
    int i;

    *out = NULL;
    if (!path || !(f = fopen(path, "rb")))
        return 0;
    if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr
        || memcmp(hdr, k_magic, 8) != 0
        || rd32(hdr + 8) != VKR_PIPEKEY_VERSION
        || rd32(hdr + 12) != VKR_PIPEKEY_WORDS
        || fseek(f, 0, SEEK_END) != 0
        || (size = ftell(f)) < (long)HDR_BYTES) {
        fclose(f);
        return 0;
    }
    n = (uint32_t)((size - (long)HDR_BYTES) / (long)REC_BYTES);
    if (n > VKR_PIPEKEY_MAX)
        n = VKR_PIPEKEY_MAX;
    if (!n || !(keys = (uint32_t *)malloc((size_t)n * sizeof *keys
                                          * VKR_PIPEKEY_WORDS))) {
        fclose(f);
        return 0;
    }
    if (fseek(f, (long)HDR_BYTES, SEEK_SET) != 0) {
        fclose(f);
        free(keys);
        return 0;
    }
    for (i = 0; i < (int)n; i++) {
        int w;
        if (fread(rec, 1, sizeof rec, f) != sizeof rec) {
            n = (uint32_t)i;
            break;
        }
        for (w = 0; w < VKR_PIPEKEY_WORDS; w++)
            keys[(size_t)i * VKR_PIPEKEY_WORDS + w] = rd32(rec + w * 4);
    }
    fclose(f);
    if (!n) {
        free(keys);
        return 0;
    }
    *out = keys;
    return (int)n;
}

int vkr_pipekey_usable(const uint32_t *key, const VkrPipeKeyConfig *cfg)
{
    uint32_t s = key[7];
    const uint32_t known = 1u | 16u | 32u | 0xFF00u;
    int i;

    if (s & ~known)
        return 0;
    if ((s >> 8) != cfg->samples)
        return 0;
    if (cfg->tags) {
        if (!(s & 16u))
            return 0;               /* built before rider tags were on */
    } else if (s & (16u | 32u)) {
        return 0;
    }
    if (cfg->eds && key[VKR_PIPEKEY_DS_WORD] != 0)
        return 0;                   /* baked depth/stencil state, not used now */
    if (key[VKR_PIPEKEY_SPEC_WORD] == 0) {
        /* interpreting key: no specialization word may be set */
        for (i = VKR_PIPEKEY_SPEC_WORD + 1; i < VKR_PIPEKEY_WORDS; i++)
            if (key[i])
                return 0;
    } else if (!cfg->spec || key[VKR_PIPEKEY_SPEC_WORD] != 1) {
        return 0;
    }
    return 1;
}

int vkr_pipekey_append(const char *path, const uint32_t *key)
{
    uint8_t hdr[HDR_BYTES], rec[REC_BYTES];
    long size;
    FILE *f;
    int w;

    if (!path)
        return 0;
    f = fopen(path, "r+b");
    if (!f) {
        f = fopen(path, "wb");
        if (!f)
            return 0;
        wr_header(hdr);
        if (fwrite(hdr, 1, sizeof hdr, f) != sizeof hdr) {
            fclose(f);
            return 0;
        }
    } else {
        if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0) {
            fclose(f);
            return 0;
        }
        if (size < (long)HDR_BYTES) {
            wr_header(hdr);
            if (fseek(f, 0, SEEK_SET) != 0 || fwrite(hdr, 1, sizeof hdr, f) != sizeof hdr) {
                fclose(f);
                return 0;
            }
            size = (long)HDR_BYTES;
        } else {
            long complete = (long)HDR_BYTES
                          + ((size - (long)HDR_BYTES) / (long)REC_BYTES) * (long)REC_BYTES;
            if (complete != size) {
                /* Drop a torn tail so the next record starts on a boundary. */
#ifdef _WIN32
                if (_chsize_s(_fileno(f), complete) != 0) {
#else
                if (ftruncate(fileno(f), (off_t)complete) != 0) {
#endif
                    fclose(f);
                    return 0;
                }
                size = complete;
            }
        }
        if (fseek(f, 0, SEEK_END) != 0) {
            fclose(f);
            return 0;
        }
    }
    for (w = 0; w < VKR_PIPEKEY_WORDS; w++)
        wr32(rec + w * 4, key[w]);
    if (fwrite(rec, 1, sizeof rec, f) != sizeof rec) {
        fclose(f);
        return 0;
    }
    return fclose(f) == 0;
}
