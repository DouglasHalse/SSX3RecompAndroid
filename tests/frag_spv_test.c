/* tests/frag_spv_test.c: the combiner SPIR-V generator (src/vk/frag_spv.c).
 * Dumps each case's module to <outdir>/frag_spv_<n>_<name>.spv (validate them
 * with spirv-val) and checks the header. The rendered comparison against the
 * reference shader is combiner_selftest() in src/vk/vkr_selftest.c. */
#include "../src/vk/frag_spv.h"
#include "combiner_cases.h"

#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(int argc, char **argv)
{
    const char *outdir = argc > 1 ? argv[1] : ".";
    unsigned i;

    for (i = 0; i < N_COMBINER_CASES; i++) {
        const CombinerCase *cs = &kCombinerCases[i];
        char path[512];
        size_t nw = 0;
        uint32_t *spv = frag_spv_compile(cs->w, cs->variants, &nw);
        FILE *f;

        CHECK(spv != NULL);
        if (!spv)
            continue;
        CHECK(nw > 100);                           /* a module, not a stub */
        CHECK(spv[0] == 0x07230203u);              /* magic */
        CHECK(spv[1] == 0x00010000u);              /* SPIR-V 1.0 */
        CHECK(spv[4] == 0u);                       /* schema */
        CHECK(spv[3] > 10u && spv[3] < 100000u);   /* ID bound */
        snprintf(path, sizeof path, "%s/frag_spv_%u_%s.spv", outdir, i, cs->name);
        if ((f = fopen(path, "wb")) != NULL) {
            fwrite(spv, sizeof spv[0], nw, f);
            fclose(f);
        } else {
            perror(path);
            fails++;
        }
        free(spv);
    }
    if (fails) {
        fprintf(stderr, "%d check(s) failed\n", fails);
        return 1;
    }
    printf("frag_spv_test: ok (%u cases)\n", (unsigned)N_COMBINER_CASES);
    return 0;
}
