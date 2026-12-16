/*
 * vkr_pipekeys.h -- the pipeline-key preload list: the keys of the graphics
 * pipelines the renderer has created, kept in a small file beside the driver
 * pipeline cache so a later run can build them in the background at startup
 * instead of compiling them mid-race.
 */
#ifndef VKR_PIPEKEYS_H
#define VKR_PIPEKEYS_H

#include <stdint.h>

/* VKR_PIPE_WORDS (10) + VKR_SPEC_WORDS (39) from vkr.c; the on-disk record
 * width is fixed so a list outlives a change to the state encoding only if
 * the version below moves with it. */
#define VKR_PIPEKEY_WORDS      49
#define VKR_PIPEKEY_VERSION    2u
#define VKR_PIPEKEY_SPEC_WORD  10   /* key[10] = 1: combiner-specialized key */
#define VKR_PIPEKEY_DS_WORD    8    /* key[8]: baked depth/stencil state */
#define VKR_PIPEKEY_VS_WORD    9    /* key[9]: vertex program hash (0 = interpreter) */
#define VKR_PIPEKEY_MAX        4096 /* at most the pipeline table's half */

typedef struct {
    unsigned samples;   /* current MSAA sample count (key[7] bits 8..15) */
    int      tags;      /* rider tags on (key[7] bits 16/32) */
    int      eds;       /* extended dynamic state on (key[8] is 0) */
    int      spec;      /* combiner specialization on (key[10] may be 1) */
} VkrPipeKeyConfig;

/* Reads the list at path. Returns the number of complete records (a malloc'd
 * array of n * VKR_PIPEKEY_WORDS words in *out, caller frees) or 0 for an
 * absent, short or foreign file (*out = NULL). */
int vkr_pipekey_load(const char *path, uint32_t **out);

/* 1 when a listed key could still be requested by a draw under cfg: the
 * configuration words it was built with match the current one. */
int vkr_pipekey_usable(const uint32_t *key, const VkrPipeKeyConfig *cfg);

/* Appends one key record (creating the file and writing its header first;
 * a torn trailing record from an interrupted write is discarded). 1 when
 * written. */
int vkr_pipekey_append(const char *path, const uint32_t *key);

#endif /* VKR_PIPEKEYS_H */
