/* tests/vkr_pipekeys_test.c: src/vk/vkr_pipekeys.c's list file and the
 * usability filter. */
#include "../src/vk/vkr_pipekeys.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_tmp.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void key_zero(uint32_t k[VKR_PIPEKEY_WORDS])
{
    memset(k, 0, VKR_PIPEKEY_WORDS * sizeof k[0]);
}

static uint32_t *key_make(unsigned samples, int tags, uint32_t ds_word, int spec)
{
    static uint32_t k[VKR_PIPEKEY_WORDS];

    key_zero(k);
    k[0] = 1;                                   /* blend on */
    k[1] = 0x302; k[2] = 0x301; k[3] = 0x8006;  /* SRC_ALPHA, ONE_MINUS_SRC_ALPHA, ADD */
    k[4] = 0xF;                                 /* colour mask */
    k[5] = 1;                                   /* GPU vertex program */
    k[6] = 0;                                   /* triangles */
    k[7] = (uint32_t)samples << 8;
    if (tags)
        k[7] |= 16u | 32u;
    k[VKR_PIPEKEY_DS_WORD] = ds_word;
    if (spec) {
        k[VKR_PIPEKEY_SPEC_WORD] = 1;
        k[VKR_PIPEKEY_SPEC_WORD + 1] = 7;
        k[VKR_PIPEKEY_WORDS - 1] = 9;
    }
    return k;
}

static long file_size(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;

    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fclose(f);
    return n;
}

int main(void)
{
    char root[512];
    char path[256], bad[256];
    uint32_t *k;
    uint32_t *got;
    long size;
    FILE *f;
    int n;

    if (!test_tmpdir(root, sizeof root, "vkr_pipekeys_test")) { perror("tmpdir"); return 2; }
    snprintf(path, sizeof path, "%s/keys.bin", root);
    snprintf(bad, sizeof bad, "%s/bad.bin", root);

    /* ---- usability filter ---- */
    k = key_make(4, 0, 0, 0);
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 1);
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){2, 0, 0, 1}) == 0);   /* other MSAA */
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 1, 0, 1}) == 0);   /* tags off key, tags on now */
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 1, 1}) == 1);   /* eds on, key[8] is 0 */
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 0}) == 1);   /* interpreting key always usable */

    k = key_make(4, 1, 0, 0);
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 1, 0, 1}) == 1);
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 0);

    k = key_make(4, 0, 0x1234, 0);
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 1);   /* baked state kept */
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 1, 1}) == 0);   /* not with eds on */

    k = key_make(4, 0, 0, 1);
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 1);
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 0}) == 0);   /* specialized, spec off */

    k = key_make(4, 0, 0, 1);
    k[VKR_PIPEKEY_SPEC_WORD] = 2;
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 0);   /* corrupt marker */
    k = key_make(4, 0, 0, 0);
    k[VKR_PIPEKEY_WORDS - 1] = 3;
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 0);   /* junk in an interpreting key */
    k = key_make(4, 0, 0, 0);
    k[7] |= 2u;
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 0);   /* unknown key[7] bit */
    k = key_make(4, 0, 0, 0);
    k[7] |= 1u;                                                           /* W-buffered */
    CHECK(vkr_pipekey_usable(k, &(VkrPipeKeyConfig){4, 0, 0, 1}) == 1);

    /* ---- list file ---- */
    got = (uint32_t *)0x1;
    CHECK(vkr_pipekey_load(path, &got) == 0);
    CHECK(got == NULL);

    k = key_make(4, 0, 0, 0);
    CHECK(vkr_pipekey_append(path, k) == 1);
    CHECK(file_size(path) == 16 + VKR_PIPEKEY_WORDS * 4);
    n = vkr_pipekey_load(path, &got);
    CHECK(n == 1);
    CHECK(n == 1 && memcmp(got, k, VKR_PIPEKEY_WORDS * 4) == 0);
    free(got);

    k = key_make(4, 0, 0, 1);
    CHECK(vkr_pipekey_append(path, k) == 1);
    n = vkr_pipekey_load(path, &got);
    CHECK(n == 2);
    CHECK(n == 2 && memcmp(got + VKR_PIPEKEY_WORDS, k, VKR_PIPEKEY_WORDS * 4) == 0);
    free(got);

    /* A torn trailing record is ignored by load and dropped by the next
     * append, so the record after it still reads back. */
    size = file_size(path);
    CHECK(test_truncate(path, size - 5) == 0);
    n = vkr_pipekey_load(path, &got);
    CHECK(n == 1);
    free(got);
    k = key_make(4, 0, 0, 1);
    k[VKR_PIPEKEY_SPEC_WORD + 1] = 11;
    CHECK(vkr_pipekey_append(path, k) == 1);
    CHECK(file_size(path) == 16 + 2 * VKR_PIPEKEY_WORDS * 4);
    n = vkr_pipekey_load(path, &got);
    CHECK(n == 2);
    CHECK(n == 2 && memcmp(got + VKR_PIPEKEY_WORDS, k, VKR_PIPEKEY_WORDS * 4) == 0);
    free(got);

    /* Foreign and short files read as empty. */
    f = fopen(bad, "wb");
    fputs("not a key list at all, shorter than a header", f);
    fclose(f);
    got = (uint32_t *)0x1;
    CHECK(vkr_pipekey_load(bad, &got) == 0);
    CHECK(got == NULL);
    f = fopen(bad, "wb");
    fwrite("SSX3PKLS", 1, 8, f);
    fputc(0, f);
    fclose(f);
    CHECK(vkr_pipekey_load(bad, &got) == 0);

    /* A wrong version is refused. */
    f = fopen(path, "r+b");
    fseek(f, 8, SEEK_SET);
    fputc((int)VKR_PIPEKEY_VERSION + 1, f);
    fclose(f);
    CHECK(vkr_pipekey_load(path, &got) == 0);

    test_unlink(path);
    test_unlink(bad);
    test_rmdir(root);
    if (fails) {
        fprintf(stderr, "%d check(s) failed\n", fails);
        return 1;
    }
    puts("vkr_pipekeys_test: ok");
    return 0;
}
