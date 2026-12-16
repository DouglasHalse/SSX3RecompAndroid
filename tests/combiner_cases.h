/* tests/combiner_cases.h: combiner states shared by tests/frag_spv_test.c (the
 * generator's unit test) and src/vk/vkr_selftest.c (the rendered comparison
 * against the toolkit's CPU reference, nv2a_rc_eval).
 *
 * w[] is spec_words()' layout (src/vk/vkr.c): w[0] SPEC, w[1..8] colour ICW,
 * w[9..16] alpha ICW, w[17..24] colour OCW, w[25..32] alpha OCW, w[33] final0,
 * w[34] final1, w[35] control (n | flags<<8), w[36] stage_program, w[37]
 * rc_seen, w[38] alpha_func.
 * Register numbers (nv2a_combiner.c): 0 zero, 1 c0, 2 c1, 3 fog, 4 v0, 5 v1,
 * 8..11 t0..t3, 12 r0. A source byte is reg | 0x10 (alpha instead of colour)
 * | mapping<<5.  OCW: bits 0-3 d2, 4-7 d1, 8-11 d3, 12- fl (bit0 dot C.D,
 * bit1 dot A.B, bit2 mux, bits 3-5 output map, 6/7 blue-to-alpha). */
#ifndef COMBINER_CASES_H
#define COMBINER_CASES_H

#include <stdint.h>
#include "../src/vk/frag_spv.h"

typedef struct {
    const char *name;
    uint32_t w[39];
    uint32_t factor0[8], factor1[8], final_c0, final_c1;
    float fog_color[4];
    float tex_scale[4][4];
    unsigned variants;                  /* FRAG_SPV_WDEPTH | FRAG_SPV_TAGS */
} CombinerCase;

static const CombinerCase kCombinerCases[] = {
    /* Combiners never programmed, no texture stage: col = v_d0. */
    {   "seen0",
        { [0] = 1 },
        {0}, {0}, 0, 0, {0.10f, 0.20f, 0.30f, 1.0f},
        {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f},
         {1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, 0 },
    /* Combiners never programmed, stage 0 textured: col = v_d0 * t0. */
    {   "seen0_tex",
        { [0] = 1, [36] = 1 },
        {0}, {0}, 0, 0, {0.10f, 0.20f, 0.30f, 1.0f},
        {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f},
         {1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, 0 },
    /* One stage: A = t0 (8), B = v0 (4) -> sum -> r0 (12); alpha the same. */
    {   "modulate",
        { [0] = 1, [1] = (8u << 24) | (4u << 16), [9] = (0x18u << 24) | (0x14u << 16),
          [17] = 12u << 8, [25] = 12u << 8, [35] = 1u, [36] = 3u, [37] = 1u },
        {0}, {0}, 0, 0, {0.10f, 0.20f, 0.30f, 1.0f},
        {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f},
         {1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, 0 },
    /* Two stages, per-stage factors (flags 0x110) and mux by r0.a >= 0.5
     * (flag 0x1): stage 0 = t0*v0 -> r0; stage 1 picks mux-> C*D = r0*t1. */
    {   "twotex_mux",
        { [0] = 1, [1] = (8u << 24) | (4u << 16), [9] = (0x18u << 24) | (0x14u << 16),
          [17] = 12u << 8, [25] = 12u << 8,
          [2] = (9u << 24) | (1u << 16) | (12u << 8) | 9u,
          [10] = (0x19u << 24) | (0x11u << 16) | (0x1Cu << 8) | 0x19u,
          [18] = (0x04u << 12) | (12u << 8), [26] = 12u << 8,
          [35] = 2u | ((0x010u | 0x100u | 0x001u) << 8),
          [36] = 3u | (3u << 5), [37] = 1u },
        {0xFF204080u, 0xFF80C020u, 0, 0, 0, 0, 0, 0},
        {0xFFFFFFFFu, 0xFF102030u, 0, 0, 0, 0, 0, 0}, 0, 0,
        {0.10f, 0.20f, 0.30f, 1.0f},
        {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f},
         {1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, 0 },
    /* One stage (as modulate) plus the final combiner: out = D + C*(1-A) + B*A
     * with A=v0, B=final_c0, C=v1, D=zero; alpha = r0.a (byte 0x1C). */
    {   "final_combiner",
        { [0] = 1, [1] = (8u << 24) | (4u << 16), [9] = (0x18u << 24) | (0x14u << 16),
          [17] = 12u << 8, [25] = 12u << 8, [33] = (4u << 24) | (1u << 16) | (5u << 8),
          [34] = (5u << 24) | (1u << 16) | (0x1Cu << 8), [35] = 1u, [36] = 3u, [37] = 1u },
        {0}, {0}, 0xFF336699u, 0xFFCC8844u, {0.10f, 0.20f, 0.30f, 1.0f},
        {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f},
         {1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, 0 },
    /* The race's most common state (from the phone's pipeline keys): one stage
     * t0*v0 -> r0, final A = v1.a (alpha instead of colour), B = r0, C = v1,
     * D = zero: out = v1*(1-v1.a) + r0*v1.a, alpha = r0.a. */
    {   "race_v1_fog",
        { [0] = 1, [1] = 0xC8C40000u, [9] = 0xD8D41010u, [17] = 0x000000C0u,
          [25] = 0x000000C0u, [33] = 0x150C0500u, [34] = 0x00001C80u,
          [35] = 0x00011101u, [36] = 0x00000001u, [37] = 1u },
        {0xFF204080u, 0xFF80C020u, 0, 0, 0, 0, 0, 0},
        {0xFFFFFFFFu, 0xFF102030u, 0, 0, 0, 0, 0, 0}, 0, 0,
        {0.10f, 0.20f, 0.30f, 1.0f},
        {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f},
         {1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, FRAG_SPV_ONE_SAMPLE },
    /* modulate with the two build variants a W-buffered, tagged draw asks for. */
    {   "modulate_wdepth_tags",
        { [0] = 1, [1] = (8u << 24) | (4u << 16), [9] = (0x18u << 24) | (0x14u << 16),
          [17] = 12u << 8, [25] = 12u << 8, [35] = 1u, [36] = 3u, [37] = 1u },
        {0}, {0}, 0, 0, {0.10f, 0.20f, 0.30f, 1.0f},
        {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f},
         {1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, 3u },
};

#define N_COMBINER_CASES (sizeof kCombinerCases / sizeof kCombinerCases[0])

#endif /* COMBINER_CASES_H */
