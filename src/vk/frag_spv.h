/* Generated combiner fragment shader: the NV2A register-combiner state of one
 * draw compiled to a small straight-line SPIR-V 1.0 module, in place of the
 * interpreter in shaders/xbox.frag (an unrolled 8-stage program an Adreno 5xx
 * driver cannot compile). */
#ifndef FRAG_SPV_H
#define FRAG_SPV_H

#include <stddef.h>
#include <stdint.h>

/* Build variants the generated module must match (xbox.frag's -D flags). */
#define FRAG_SPV_WDEPTH  1u   /* W-buffered draw: writes gl_FragDepth */
#define FRAG_SPV_TAGS    2u   /* rider tags: out_src1, tag in out_color.a */
#define FRAG_SPV_ONE_SAMPLE 4u /* 1 sample per pixel: no gl_SampleMask write and
                                  no partial-coverage alpha test */

/* Compile the 39 combiner words of spec_words() (src/vk/vkr.c: SPEC + S0..S37)
 * for the given FRAG_SPV_* variants. Returns a malloc'd SPIR-V word buffer and
 * its length in *words_out, or NULL on allocation failure. */
uint32_t *frag_spv_compile(const uint32_t *w, unsigned variants, size_t *words_out);

#endif /* FRAG_SPV_H */
