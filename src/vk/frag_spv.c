/* Generated combiner fragment shader (frag_spv.h).
 *
 * xbox.frag interprets the 39 combiner words of spec_words() per pixel with an
 * unrolled 8-stage interpreter and 38 specialization constants. On an Adreno
 * 540 that module never finishes compiling (issue #41), and even where it does
 * compile the interpreter costs far more than the combiners themselves. This
 * emits one small straight-line SPIR-V 1.0 module for one combiner state:
 * the same arithmetic as xbox.frag with the state baked in, the same ABI
 * (varyings, push constants at offset 64, RC block at set 0 binding 4, the
 * samplers at binding 0, the FRAG_SPV_WDEPTH/FRAG_SPV_TAGS variants).
 */
#include "frag_spv.h"

#include <stdlib.h>
#include <string.h>

/* ---- buffer and instruction emitters ----------------------------------- */

typedef struct {
    uint32_t *w;
    size_t len, cap;
    uint32_t next_id;
    int oom;
} Buf;

static int reserve(Buf *b, size_t extra)
{
    size_t ncap;
    uint32_t *nw;

    if (b->len + extra <= b->cap)
        return 1;
    ncap = b->cap ? b->cap * 2 : 1024;
    while (ncap < b->len + extra)
        ncap *= 2;
    if (!(nw = (uint32_t *)realloc(b->w, ncap * sizeof *nw))) {
        b->oom = 1;
        return 0;
    }
    b->w = nw;
    b->cap = ncap;
    return 1;
}

static void emit(Buf *b, uint32_t word)
{
    if (reserve(b, 1))
        b->w[b->len++] = word;
}

static void emit_op(Buf *b, uint16_t op, uint16_t wc)
{
    emit(b, ((uint32_t)wc << 16) | op);
}

static void emit_str(Buf *b, const char *s)
{
    size_t n = strlen(s) + 1, i, k;

    for (i = 0; i < (n + 3) / 4; i++) {
        uint32_t w = 0;
        for (k = 0; k < 4; k++) {
            size_t j = i * 4 + k;
            if (j < n)
                w |= (uint32_t)(unsigned char)s[j] << (k * 8);
        }
        emit(b, w);
    }
}

static uint32_t new_id(Buf *b)
{
    return b->next_id++;
}

/* ---- SPIR-V constants -------------------------------------------------- */

enum {
    SpvOpExtInstImport = 11,
    SpvOpMemoryModel = 14,
    SpvOpEntryPoint = 15,
    SpvOpExecutionMode = 16,
    SpvOpCapability = 17,
    SpvOpTypeVoid = 19,
    SpvOpTypeBool = 20,
    SpvOpTypeInt = 21,
    SpvOpTypeFloat = 22,
    SpvOpTypeVector = 23,
    SpvOpTypeImage = 25,
    SpvOpTypeSampledImage = 27,
    SpvOpTypeArray = 28,
    SpvOpTypeStruct = 30,
    SpvOpTypePointer = 32,
    SpvOpTypeFunction = 33,
    SpvOpConstant = 43,
    SpvOpConstantComposite = 44,
    SpvOpFunction = 54,
    SpvOpFunctionEnd = 56,
    SpvOpVariable = 59,
    SpvOpLoad = 61,
    SpvOpStore = 62,
    SpvOpAccessChain = 65,
    SpvOpDecorate = 71,
    SpvOpMemberDecorate = 72,
    SpvOpCompositeConstruct = 80,
    SpvOpCompositeExtract = 81,
    SpvOpImageSampleImplicitLod = 87,
    SpvOpConvertFToU = 109,
    SpvOpConvertFToS = 110,
    SpvOpConvertUToF = 112,
    SpvOpBitcast = 124,
    SpvOpFNegate = 127,
    SpvOpIAdd = 128,
    SpvOpFAdd = 129,
    SpvOpISub = 130,
    SpvOpFSub = 131,
    SpvOpFMul = 133,
    SpvOpFDiv = 136,
    SpvOpDot = 148,
    SpvOpLogicalOr = 166,
    SpvOpLogicalAnd = 167,
    SpvOpLogicalNot = 168,
    SpvOpSelect = 169,
    SpvOpIEqual = 170,
    SpvOpINotEqual = 171,
    SpvOpFOrdEqual = 180,
    SpvOpFUnordNotEqual = 183,
    SpvOpFOrdLessThan = 184,
    SpvOpFOrdGreaterThan = 186,
    SpvOpFOrdLessThanEqual = 188,
    SpvOpFOrdGreaterThanEqual = 190,
    SpvOpShiftRightLogical = 194,
    SpvOpShiftLeftLogical = 196,
    SpvOpBitwiseAnd = 199,
    SpvOpFwidth = 209,
    SpvOpSelectionMerge = 247,
    SpvOpLabel = 248,
    SpvOpBranch = 249,
    SpvOpBranchConditional = 250,
    SpvOpKill = 252,
    SpvOpReturn = 253
};

enum {
    SC_UniformConstant = 0,
    SC_Input = 1,
    SC_Uniform = 2,
    SC_Output = 3,
    SC_PushConstant = 9
};

enum {
    Dec_Block = 2,
    Dec_ArrayStride = 6,
    Dec_BuiltIn = 11,
    Dec_Location = 30,
    Dec_Index = 32,
    Dec_Binding = 33,
    Dec_DescriptorSet = 34,
    Dec_Offset = 35
};

enum {
    BI_FragCoord = 15,
    BI_PointCoord = 16,
    BI_SampleMask = 20,
    BI_FragDepth = 22
};

enum { EM_OriginUpperLeft = 7, EM_DepthReplacing = 12 };

/* GLSL.std.450 extended instructions */
enum { GLSL_FAbs = 4, GLSL_Floor = 8, GLSL_FMin = 37, GLSL_FMax = 40, GLSL_FClamp = 43 };

/* Members of the RC uniform block (xbox.frag's `RC`; the offsets in vkr.h). */
enum {
    RC_FACTOR0 = 4, RC_FACTOR1 = 5, RC_FINAL_W = 6, RC_FOG_COLOR = 8, RC_TEXSCALE = 9
};

/* The float constants the emitter may ask for; all declared before the body. */
static const float kFc[] = {
    0.0f, 0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, -1.0f, -2.0f, -0.5f, 0.001f, 255.0f
};
#define N_FC ((int)(sizeof kFc / sizeof kFc[0]))

/* ---- generation state --------------------------------------------------- */

typedef struct {
    Buf b;
    uint32_t glsl;
    const uint32_t *w;
    unsigned variants;
    int one_sample;                     /* FRAG_SPV_ONE_SAMPLE: no gl_SampleMask */
    /* baked words */
    uint32_t control, flags, nstages, stage_program, rc_seen, alpha_func, final0, final1;
    /* types */
    uint32_t t_void, t_bool, t_u32, t_i32, t_f32, t_v2f, t_v3f, t_v4f, t_v4u;
    uint32_t t_bvec3, t_bvec4;
    uint32_t t_img, t_sampimg, t_samparr, t_uv4x2, t_texscale, t_rc, t_pc, t_mask, t_fn;
    uint32_t p_in_v4f, p_in_f32, p_in_v2f, p_out_v4f, p_out_f32, p_out_i32;
    uint32_t p_samparr, p_sampimg, p_rc, p_rc_u32, p_rc_v4f, p_rc_f32;
    uint32_t p_pc, p_pc_u32, p_pc_f32, p_mask, p_mask_el;
    /* constants */
    uint32_t c_u[16], c_u16, c_u24, c_u255, c_i[16], c_im1;
    uint32_t fc[N_FC];
    uint32_t c_v3_0, c_v3_1, c_v3_05, c_v3_2, c_v3_4, c_v3_m1, c_v4_0, c_v4_1, c_v4_01;
    /* interface variables */
    uint32_t main_id, v_d0, v_d1, v_fog, v_tex[4], v_gx, v_pointcoord, v_fragcoord;
    uint32_t v_out_color, v_out_src1, v_fragdepth, v_mask;
    uint32_t v_samp, v_rc, v_pc;
} Gen;

static uint32_t kf(Gen *g, float v)
{
    int i;

    for (i = 0; i < N_FC; i++)
        if (kFc[i] == v)
            return g->fc[i];
    g->b.oom = 1;                               /* a constant missing from kFc */
    return g->fc[0];
}

static uint32_t u32c(Gen *g, uint32_t v)
{
    if (v < 16)
        return g->c_u[v];
    if (v == 16)
        return g->c_u16;
    if (v == 24)
        return g->c_u24;
    if (v == 255)
        return g->c_u255;
    g->b.oom = 1;
    return g->c_u[0];
}

static uint32_t i32c(Gen *g, int32_t v)
{
    if (v >= 0 && v < 16)
        return g->c_i[v];
    if (v == -1)
        return g->c_im1;
    g->b.oom = 1;
    return g->c_i[0];
}

/* ---- instruction helpers ------------------------------------------------ */

static uint32_t op1(Gen *g, uint16_t op, uint32_t ty, uint32_t a)
{
    uint32_t id = new_id(&g->b);
    emit_op(&g->b, op, 4); emit(&g->b, ty); emit(&g->b, id); emit(&g->b, a);
    return id;
}

static uint32_t op2(Gen *g, uint16_t op, uint32_t ty, uint32_t a, uint32_t b)
{
    uint32_t id = new_id(&g->b);
    emit_op(&g->b, op, 5); emit(&g->b, ty); emit(&g->b, id);
    emit(&g->b, a); emit(&g->b, b);
    return id;
}

static uint32_t op3(Gen *g, uint16_t op, uint32_t ty, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t id = new_id(&g->b);
    emit_op(&g->b, op, 6); emit(&g->b, ty); emit(&g->b, id);
    emit(&g->b, a); emit(&g->b, b); emit(&g->b, c);
    return id;
}

static uint32_t ext1(Gen *g, uint32_t inst, uint32_t ty, uint32_t a)
{
    uint32_t id = new_id(&g->b);
    emit_op(&g->b, 12 /* OpExtInst */, 6);
    emit(&g->b, ty); emit(&g->b, id); emit(&g->b, g->glsl); emit(&g->b, inst); emit(&g->b, a);
    return id;
}

static uint32_t ext2(Gen *g, uint32_t inst, uint32_t ty, uint32_t a, uint32_t b)
{
    uint32_t id = new_id(&g->b);
    emit_op(&g->b, 12, 7);
    emit(&g->b, ty); emit(&g->b, id); emit(&g->b, g->glsl); emit(&g->b, inst);
    emit(&g->b, a); emit(&g->b, b);
    return id;
}

static uint32_t ext3(Gen *g, uint32_t inst, uint32_t ty, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t id = new_id(&g->b);
    emit_op(&g->b, 12, 8);
    emit(&g->b, ty); emit(&g->b, id); emit(&g->b, g->glsl); emit(&g->b, inst);
    emit(&g->b, a); emit(&g->b, b); emit(&g->b, c);
    return id;
}

static uint32_t ld(Gen *g, uint32_t ty, uint32_t ptr)
{
    return op1(g, SpvOpLoad, ty, ptr);
}

static void st(Gen *g, uint32_t ptr, uint32_t val)
{
    emit_op(&g->b, SpvOpStore, 3);
    emit(&g->b, ptr);
    emit(&g->b, val);
}

static uint32_t chain(Gen *g, uint32_t pty, uint32_t base, uint32_t n, const uint32_t *idx)
{
    uint32_t id = new_id(&g->b), i;

    emit_op(&g->b, SpvOpAccessChain, (uint16_t)(4 + n));
    emit(&g->b, pty); emit(&g->b, id); emit(&g->b, base);
    for (i = 0; i < n; i++)
        emit(&g->b, idx[i]);
    return id;
}

static uint32_t chain1(Gen *g, uint32_t pty, uint32_t base, uint32_t a)
{
    uint32_t i[1];
    i[0] = a;
    return chain(g, pty, base, 1, i);
}

static uint32_t chain2(Gen *g, uint32_t pty, uint32_t base, uint32_t a, uint32_t b)
{
    uint32_t i[2];
    i[0] = a; i[1] = b;
    return chain(g, pty, base, 2, i);
}

static uint32_t chain3(Gen *g, uint32_t pty, uint32_t base, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t i[3];
    i[0] = a; i[1] = b; i[2] = c;
    return chain(g, pty, base, 3, i);
}

/* Set an unsigned complement of consts for the helpers below. */

static uint32_t ex(Gen *g, uint32_t ty, uint32_t vec, uint32_t c)
{
    uint32_t id = new_id(&g->b);

    emit_op(&g->b, SpvOpCompositeExtract, 5);
    emit(&g->b, ty); emit(&g->b, id); emit(&g->b, vec); emit(&g->b, c);
    return id;
}

static uint32_t mk2(Gen *g, uint32_t a, uint32_t b)
{
    uint32_t id = new_id(&g->b);

    emit_op(&g->b, SpvOpCompositeConstruct, 5);
    emit(&g->b, g->t_v2f); emit(&g->b, id); emit(&g->b, a); emit(&g->b, b);
    return id;
}

static uint32_t mk3(Gen *g, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t id = new_id(&g->b);

    emit_op(&g->b, SpvOpCompositeConstruct, 6);
    emit(&g->b, g->t_v3f); emit(&g->b, id);
    emit(&g->b, a); emit(&g->b, b); emit(&g->b, c);
    return id;
}

static uint32_t mk4(Gen *g, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t id = new_id(&g->b);

    emit_op(&g->b, SpvOpCompositeConstruct, 7);
    emit(&g->b, g->t_v4f); emit(&g->b, id);
    emit(&g->b, a); emit(&g->b, b); emit(&g->b, c); emit(&g->b, d);
    return id;
}

static uint32_t sel(Gen *g, uint32_t ty, uint32_t cond, uint32_t a, uint32_t b)
{
    return op3(g, SpvOpSelect, ty, cond, a, b);
}

/* SPIR-V 1.0 OpSelect with a scalar condition needs a vector condition of the
 * result's size: splat the bool first. */
static uint32_t sel_vec(Gen *g, uint32_t ty, uint32_t cond, uint32_t a, uint32_t b)
{
    uint32_t n = ty == g->t_v4f ? 4u : 3u;
    uint32_t cid = new_id(&g->b), i;

    emit_op(&g->b, SpvOpCompositeConstruct, (uint16_t)(3 + n));
    emit(&g->b, n == 4u ? g->t_bvec4 : g->t_bvec3);
    emit(&g->b, cid);
    for (i = 0; i < n; i++)
        emit(&g->b, cond);
    return op3(g, SpvOpSelect, ty, cid, a, b);
}

static uint32_t v3s(Gen *g, float f)
{
    if (f == 0.0f) return g->c_v3_0;
    if (f == 1.0f) return g->c_v3_1;
    if (f == 0.5f) return g->c_v3_05;
    if (f == 2.0f) return g->c_v3_2;
    if (f == 4.0f) return g->c_v3_4;
    if (f == -1.0f) return g->c_v3_m1;
    g->b.oom = 1;                               /* missing from the vector constants */
    return g->c_v3_0;
}

/* ---- RC block and push-constant reads ------------------------------------ */

static uint32_t rc_u32_word(Gen *g, uint32_t member, uint32_t word)
{
    uint32_t p = chain3(g, g->p_rc_u32, g->v_rc,
                        i32c(g, (int32_t)member), u32c(g, word >> 2), u32c(g, word & 3));
    return ld(g, g->t_u32, p);
}

/* One uint component of a plain uvec4 member (final_w = final0, final1,
 * final_c0, final_c1 at words 0..3). */
static uint32_t rc_uvec_word(Gen *g, uint32_t member, uint32_t comp)
{
    return ld(g, g->t_u32, chain2(g, g->p_rc_u32, g->v_rc,
                                  i32c(g, (int32_t)member), u32c(g, comp)));
}

static uint32_t rc_vec4(Gen *g, uint32_t member)
{
    return ld(g, g->t_v4f, chain1(g, g->p_rc_v4f, g->v_rc, i32c(g, (int32_t)member)));
}

static uint32_t tex_scale(Gen *g, uint32_t st, uint32_t comp)
{
    uint32_t p = chain3(g, g->p_rc_f32, g->v_rc,
                        i32c(g, RC_TEXSCALE), u32c(g, st), u32c(g, comp));
    return ld(g, g->t_f32, p);
}

static uint32_t pc_u32(Gen *g, int member)
{
    return ld(g, g->t_u32, chain1(g, g->p_pc_u32, g->v_pc, i32c(g, member)));
}

static uint32_t pc_f32(Gen *g, int member)
{
    return ld(g, g->t_f32, chain1(g, g->p_pc_f32, g->v_pc, i32c(g, member)));
}

static uint32_t sample(Gen *g, uint32_t st, uint32_t uv)
{
    uint32_t si = ld(g, g->t_sampimg, chain1(g, g->p_sampimg, g->v_samp, u32c(g, st)));

    return op2(g, SpvOpImageSampleImplicitLod, g->t_v4f, si, uv);
}

/* ---- xbox.frag's arithmetic, with the state baked in -------------------- */

/* map_in1(x, byte) from xbox.frag: PS_INPUTMAPPING by bits 5-7 of the byte. */
static uint32_t map_in1(Gen *g, uint32_t x, uint32_t byte)
{
    uint32_t p = ext2(g, GLSL_FMax, g->t_f32, x, kf(g, 0.0f));

    switch ((byte >> 5) & 7u) {
    case 0u: return p;
    case 1u: return op2(g, SpvOpFSub, g->t_f32, kf(g, 1.0f),
                        ext3(g, GLSL_FClamp, g->t_f32, x, kf(g, 0.0f), kf(g, 1.0f)));
    case 2u: return op2(g, SpvOpFSub, g->t_f32, op2(g, SpvOpFMul, g->t_f32, kf(g, 2.0f), p),
                        kf(g, 1.0f));
    case 3u: return op2(g, SpvOpFAdd, g->t_f32, op2(g, SpvOpFMul, g->t_f32, kf(g, -2.0f), p),
                        kf(g, 1.0f));
    case 4u: return op2(g, SpvOpFSub, g->t_f32, p, kf(g, 0.5f));
    case 5u: return op2(g, SpvOpFSub, g->t_f32, kf(g, 0.5f), p);
    case 6u: return x;
    default: return op1(g, SpvOpFNegate, g->t_f32, x);
    }
}

/* map_out(x, m) from xbox.frag, clamped to -1..1. */
static uint32_t map_out1(Gen *g, uint32_t x, uint32_t m)
{
    uint32_t f = g->t_f32;

    switch (m) {
    case 0x08u: x = op2(g, SpvOpFSub, f, x, kf(g, 0.5f)); break;
    case 0x10u: x = op2(g, SpvOpFMul, f, x, kf(g, 2.0f)); break;
    case 0x18u: x = op2(g, SpvOpFMul, f, op2(g, SpvOpFSub, f, x, kf(g, 0.5f)), kf(g, 2.0f)); break;
    case 0x20u: x = op2(g, SpvOpFMul, f, x, kf(g, 4.0f)); break;
    case 0x30u: x = op2(g, SpvOpFMul, f, x, kf(g, 0.5f)); break;
    default: break;
    }
    return ext3(g, GLSL_FClamp, f, x, kf(g, -1.0f), kf(g, 1.0f));
}

static uint32_t map_out3(Gen *g, uint32_t x, uint32_t m)
{
    uint32_t v = g->t_v3f;

    switch (m) {
    case 0x08u: x = op2(g, SpvOpFSub, v, x, v3s(g, 0.5f)); break;
    case 0x10u: x = op2(g, SpvOpFMul, v, x, v3s(g, 2.0f)); break;
    case 0x18u: x = op2(g, SpvOpFMul, v,
                        op2(g, SpvOpFSub, v, x, v3s(g, 0.5f)), v3s(g, 2.0f)); break;
    case 0x20u: x = op2(g, SpvOpFMul, v, x, v3s(g, 4.0f)); break;
    case 0x30u: x = op2(g, SpvOpFMul, v, x, v3s(g, 0.5f)); break;
    default: break;
    }
    return ext3(g, GLSL_FClamp, v, x, v3s(g, -1.0f), v3s(g, 1.0f));
}

/* read_rgb / read_alpha from xbox.frag: reg | alpha-instead-of-colour | map. */
static uint32_t read_rgb(Gen *g, const uint32_t R[16], uint32_t byte)
{
    uint32_t r = R[byte & 15u], a, b, c;

    if (byte & 0x10u) {
        a = map_in1(g, ex(g, g->t_f32, r, 3), byte);
        return mk3(g, a, a, a);
    }
    a = map_in1(g, ex(g, g->t_f32, r, 0), byte);
    b = map_in1(g, ex(g, g->t_f32, r, 1), byte);
    c = map_in1(g, ex(g, g->t_f32, r, 2), byte);
    return mk3(g, a, b, c);
}

static uint32_t read_alpha(Gen *g, const uint32_t R[16], uint32_t byte)
{
    uint32_t r = R[byte & 15u];
    uint32_t x = ex(g, g->t_f32, r, (byte & 0x10u) ? 3u : 2u);

    return map_in1(g, x, byte);
}

static uint32_t unpack_argb(Gen *g, uint32_t c)
{
    uint32_t r, gg, b, a;

    r = op1(g, SpvOpConvertUToF, g->t_f32,
            op2(g, SpvOpBitwiseAnd, g->t_u32,
                op2(g, SpvOpShiftRightLogical, g->t_u32, c, u32c(g, 16)), u32c(g, 255)));
    gg = op1(g, SpvOpConvertUToF, g->t_f32,
             op2(g, SpvOpBitwiseAnd, g->t_u32,
                 op2(g, SpvOpShiftRightLogical, g->t_u32, c, u32c(g, 8)), u32c(g, 255)));
    b = op1(g, SpvOpConvertUToF, g->t_f32,
            op2(g, SpvOpBitwiseAnd, g->t_u32, c, u32c(g, 255)));
    a = op1(g, SpvOpConvertUToF, g->t_f32,
            op2(g, SpvOpShiftRightLogical, g->t_u32, c, u32c(g, 24)));
    return mk4(g, op2(g, SpvOpFDiv, g->t_f32, r, kf(g, 255.0f)),
               op2(g, SpvOpFDiv, g->t_f32, gg, kf(g, 255.0f)),
               op2(g, SpvOpFDiv, g->t_f32, b, kf(g, 255.0f)),
               op2(g, SpvOpFDiv, g->t_f32, a, kf(g, 255.0f)));
}

static uint32_t rgb3(Gen *g, uint32_t v4)
{
    return mk3(g, ex(g, g->t_f32, v4, 0), ex(g, g->t_f32, v4, 1), ex(g, g->t_f32, v4, 2));
}

static uint32_t with_rgb(Gen *g, uint32_t old, uint32_t v3, int set_alpha)
{
    uint32_t a = set_alpha ? ex(g, g->t_f32, v3, 2) : ex(g, g->t_f32, old, 3);

    return mk4(g, ex(g, g->t_f32, v3, 0), ex(g, g->t_f32, v3, 1), ex(g, g->t_f32, v3, 2), a);
}

static uint32_t with_alpha(Gen *g, uint32_t old, uint32_t a)
{
    return mk4(g, ex(g, g->t_f32, old, 0), ex(g, g->t_f32, old, 1), ex(g, g->t_f32, old, 2), a);
}

/* One texture stage: xbox.frag's stage_fetch(), modes 0..4. */
static uint32_t fetch_stage(Gen *g, uint32_t st, uint32_t mode, const uint32_t vtex[4])
{
    uint32_t c, qv, u, v, uv, reg, tz, ra, ad, ra2, out;

    if (mode == 0u)
        return g->c_v4_01;
    c = vtex[st];
    if (st == 3u) {
        /* stage 3 coordinates = gl_PointCoord when pc.point_sprite & 1 */
        uint32_t one = u32c(g, 1);
        uint32_t cond = op2(g, SpvOpINotEqual, g->t_bool,
                            op2(g, SpvOpBitwiseAnd, g->t_u32, pc_u32(g, 3), one), u32c(g, 0));
        uint32_t pcv = ld(g, g->t_v2f, g->v_pointcoord);
        uint32_t pv = mk4(g, ex(g, g->t_f32, pcv, 0), ex(g, g->t_f32, pcv, 1),
                          kf(g, 1.0f), kf(g, 1.0f));
        c = sel_vec(g, g->t_v4f, cond, pv, c);
    }
    if (mode == 4u)
        return ext3(g, GLSL_FClamp, g->t_v4f, c, g->c_v4_0, g->c_v4_1);

    /* modes 1..3: (c.xy / q) * tex_scale[st].xy */
    qv = sel(g, g->t_f32,
             op2(g, SpvOpFUnordNotEqual, g->t_bool, ex(g, g->t_f32, c, 3), kf(g, 0.0f)),
             ex(g, g->t_f32, c, 3), kf(g, 1.0f));
    u = op2(g, SpvOpFMul, g->t_f32,
            op2(g, SpvOpFDiv, g->t_f32, ex(g, g->t_f32, c, 0), qv), tex_scale(g, st, 0));
    v = op2(g, SpvOpFMul, g->t_f32,
            op2(g, SpvOpFDiv, g->t_f32, ex(g, g->t_f32, c, 1), qv), tex_scale(g, st, 1));
    uv = mk2(g, u, v);
    reg = sample(g, st, uv);
    tz = tex_scale(g, st, 2);
    ra = ex(g, g->t_f32, reg, 3);
    ad = ext2(g, GLSL_FMin, g->t_f32, op2(g, SpvOpFMul, g->t_f32, ra, kf(g, 2.0f)), kf(g, 1.0f));
    ra2 = sel(g, g->t_f32, op2(g, SpvOpFOrdLessThan, g->t_bool, tz, kf(g, -0.5f)), ad, ra);
    out = mk4(g, ex(g, g->t_f32, reg, 0), ex(g, g->t_f32, reg, 1), ex(g, g->t_f32, reg, 2), ra2);

    if (mode == 3u) {
        /* Cube map, six faces stacked in one texture (xbox.frag's mode 3). */
        uint32_t rx = ex(g, g->t_f32, c, 0), ry = ex(g, g->t_f32, c, 1), rz = ex(g, g->t_f32, c, 2);
        uint32_t ax = ext1(g, GLSL_FAbs, g->t_f32, rx);
        uint32_t ay = ext1(g, GLSL_FAbs, g->t_f32, ry);
        uint32_t az = ext1(g, GLSL_FAbs, g->t_f32, rz);
        uint32_t cx = op2(g, SpvOpLogicalAnd, g->t_bool,
                          op2(g, SpvOpFOrdGreaterThanEqual, g->t_bool, ax, ay),
                          op2(g, SpvOpFOrdGreaterThanEqual, g->t_bool, ax, az));
        uint32_t cy = op2(g, SpvOpFOrdGreaterThanEqual, g->t_bool, ay, az);
        uint32_t xpos = op2(g, SpvOpFOrdGreaterThan, g->t_bool, rx, kf(g, 0.0f));
        uint32_t ypos = op2(g, SpvOpFOrdGreaterThan, g->t_bool, ry, kf(g, 0.0f));
        uint32_t zpos = op2(g, SpvOpFOrdGreaterThan, g->t_bool, rz, kf(g, 0.0f));
        uint32_t nrz = op1(g, SpvOpFNegate, g->t_f32, rz);
        uint32_t nry = op1(g, SpvOpFNegate, g->t_f32, ry);
        uint32_t nrx = op1(g, SpvOpFNegate, g->t_f32, rx);
        uint32_t ma_x = ax, ma_y = ay, ma_z = az;
        uint32_t sc_x = sel(g, g->t_f32, xpos, nrz, rz), sc_y = rx, sc_z = sel(g, g->t_f32, zpos, rx, nrx);
        uint32_t tc_x = nry, tc_y = sel(g, g->t_f32, ypos, rz, nrz), tc_z = nry;
        uint32_t fa_x = sel(g, g->t_f32, xpos, kf(g, 0.0f), kf(g, 1.0f));
        uint32_t fa_y = sel(g, g->t_f32, ypos, kf(g, 2.0f), kf(g, 3.0f));
        uint32_t fa_z = sel(g, g->t_f32, zpos, kf(g, 4.0f), kf(g, 5.0f));
        uint32_t ma = sel(g, g->t_f32, cx, ma_x, sel(g, g->t_f32, cy, ma_y, ma_z));
        uint32_t sc = sel(g, g->t_f32, cx, sc_x, sel(g, g->t_f32, cy, sc_y, sc_z));
        uint32_t tc = sel(g, g->t_f32, cx, tc_x, sel(g, g->t_f32, cy, tc_y, tc_z));
        uint32_t face = sel(g, g->t_f32, cx, fa_x, sel(g, g->t_f32, cy, fa_y, fa_z));
        uint32_t h, cu, cv, lo, hi, cuv, creg, iscube;

        ma = sel(g, g->t_f32, op2(g, SpvOpFOrdEqual, g->t_bool, ma, kf(g, 0.0f)), kf(g, 1.0f), ma);
        h = tex_scale(g, st, 3);
        cu = op2(g, SpvOpFMul, g->t_f32,
                 op2(g, SpvOpFAdd, g->t_f32, op2(g, SpvOpFDiv, g->t_f32, sc, ma), kf(g, 1.0f)),
                 kf(g, 0.5f));
        cv = op2(g, SpvOpFMul, g->t_f32,
                 op2(g, SpvOpFAdd, g->t_f32, op2(g, SpvOpFDiv, g->t_f32, tc, ma), kf(g, 1.0f)),
                 kf(g, 0.5f));
        lo = op2(g, SpvOpFDiv, g->t_f32, kf(g, 0.5f), h);
        hi = op2(g, SpvOpFSub, g->t_f32, kf(g, 1.0f), lo);
        cv = ext3(g, GLSL_FClamp, g->t_f32, cv, lo, hi);
        cuv = mk2(g, cu, op2(g, SpvOpFDiv, g->t_f32,
                             op2(g, SpvOpFAdd, g->t_f32, face, cv), kf(g, 6.0f)));
        creg = sample(g, st, cuv);
        iscube = op2(g, SpvOpFOrdGreaterThan, g->t_bool, tz, kf(g, 0.5f));
        out = sel_vec(g, g->t_v4f, iscube, creg, out);
    }
    return out;
}

/* True when a combiner's source bytes name register r. */
static int stage_refs(uint32_t icw, uint32_t aicw, uint32_t r)
{
    int k;

    for (k = 0; k < 4; k++)
        if (((icw >> (8 * k)) & 15u) == r || ((aicw >> (8 * k)) & 15u) == r)
            return 1;
    return 0;
}

/* xbox.frag's rc_stage(s, flags), every word of the stage baked. Emits only
 * the outputs that are stored and the inputs they read: the rest would be
 * dead code, and the phone's shader compiler has to be spared it. */
static void emit_stage(Gen *g, uint32_t R[16], uint32_t s)
{
    uint32_t icw = g->w[1 + s], aicw = g->w[9 + s];
    uint32_t ocw = g->w[17 + s], aocw = g->w[25 + s];
    uint32_t fl = ocw >> 12, afl = aocw >> 12;
    uint32_t i0 = (g->flags & 0x010u) ? s : 0u;
    uint32_t i1 = (g->flags & 0x100u) ? s : 0u;
    uint32_t r0a, mux = 0, A, B, C, D, aA, aB, aC, aD;
    uint32_t pab, pcd, sum, ab, cd, ms, apab, apcd, asum, aab, acd, ams;
    uint32_t d1 = (ocw >> 4) & 15u, d2 = ocw & 15u, d3 = (ocw >> 8) & 15u;
    uint32_t a1 = (aocw >> 4) & 15u, a2 = aocw & 15u, a3 = (aocw >> 8) & 15u;

    if (stage_refs(icw, aicw, 1u))
        R[1] = unpack_argb(g, rc_u32_word(g, RC_FACTOR0, i0));
    if (stage_refs(icw, aicw, 2u))
        R[2] = unpack_argb(g, rc_u32_word(g, RC_FACTOR1, i1));

    if ((d3 && (fl & 4u)) || (a3 && (afl & 4u))) {
        r0a = ex(g, g->t_f32, R[12], 3);
        if (g->flags & 1u) {
            mux = op2(g, SpvOpFOrdGreaterThanEqual, g->t_bool, r0a, kf(g, 0.5f));
        } else {
            uint32_t iv = op1(g, SpvOpConvertFToS, g->t_i32,
                              op2(g, SpvOpFMul, g->t_f32, r0a, kf(g, 255.0f)));
            uint32_t m1 = op2(g, SpvOpBitwiseAnd, g->t_i32, iv, i32c(g, 1));
            mux = op2(g, SpvOpINotEqual, g->t_bool, m1, i32c(g, 0));
        }
    }

    if (d1 || d2 || d3) {
        A = read_rgb(g, R, icw >> 24); B = read_rgb(g, R, icw >> 16);
        C = read_rgb(g, R, icw >> 8);  D = read_rgb(g, R, icw);
        if (fl & 2u) {
            uint32_t d = op2(g, SpvOpDot, g->t_f32, A, B);
            pab = mk3(g, d, d, d);
        } else {
            pab = op2(g, SpvOpFMul, g->t_v3f, A, B);
        }
        if (fl & 1u) {
            uint32_t d = op2(g, SpvOpDot, g->t_f32, C, D);
            pcd = mk3(g, d, d, d);
        } else {
            pcd = op2(g, SpvOpFMul, g->t_v3f, C, D);
        }
        if (d3) {
            sum = (fl & 4u) ? sel_vec(g, g->t_v3f, mux, pcd, pab)
                            : op2(g, SpvOpFAdd, g->t_v3f, pab, pcd);
            ms = map_out3(g, sum, fl & 0x38u);
        }
        if (d1) ab = map_out3(g, pab, fl & 0x38u);
        if (d2) cd = map_out3(g, pcd, fl & 0x38u);
    }
    if (a1 || a2 || a3) {
        aA = read_alpha(g, R, aicw >> 24); aB = read_alpha(g, R, aicw >> 16);
        aC = read_alpha(g, R, aicw >> 8);  aD = read_alpha(g, R, aicw);
        apab = op2(g, SpvOpFMul, g->t_f32, aA, aB);
        apcd = op2(g, SpvOpFMul, g->t_f32, aC, aD);
        if (a3) {
            asum = (afl & 4u) ? sel(g, g->t_f32, mux, apcd, apab)
                              : op2(g, SpvOpFAdd, g->t_f32, apab, apcd);
            ams = map_out1(g, asum, afl & 0x38u);
        }
        if (a1) aab = map_out1(g, apab, afl & 0x38u);
        if (a2) acd = map_out1(g, apcd, afl & 0x38u);
    }
    if (d1) R[d1] = with_rgb(g, R[d1], ab, (fl & 0x80u) != 0);
    if (d2) R[d2] = with_rgb(g, R[d2], cd, (fl & 0x40u) != 0);
    if (d3) R[d3] = with_rgb(g, R[d3], ms, 0);
    if (a1) R[a1] = with_alpha(g, R[a1], aab);
    if (a2) R[a2] = with_alpha(g, R[a2], acd);
    if (a3) R[a3] = with_alpha(g, R[a3], ams);
    R[0] = g->c_v4_0;
}

/* True when one of the final combiner's six source bytes names register r. */
static int final_refs(uint32_t f0, uint32_t f1, uint32_t r)
{
    uint32_t b[6];

    b[0] = f0 >> 24; b[1] = f0 >> 16; b[2] = f0 >> 8; b[3] = f0;
    b[4] = f1 >> 24; b[5] = f1 >> 16;
    return (b[0] & 15u) == r || (b[1] & 15u) == r || (b[2] & 15u) == r
        || (b[3] & 15u) == r || (b[4] & 15u) == r || (b[5] & 15u) == r;
}

/* xbox.frag's final combiner; col = D + C*(1-A) + B*A, alpha = G. R[14] and
 * R[15] (and final_c0/final_c1 in R[1]/R[2]) are emitted only when an operand
 * reads them -- the formula usually reads none of them. */
static uint32_t final_colour(Gen *g, uint32_t R[16])
{
    uint32_t f0 = g->final0, f1 = g->final1, ff = f1 & 255u;
    uint32_t a, b, sum, E, F, A, B, C, D, rgb, ef;

    if (final_refs(f0, f1, 1u))
        R[1] = unpack_argb(g, rc_uvec_word(g, RC_FINAL_W, 2));   /* final_c0 */
    if (final_refs(f0, f1, 2u))
        R[2] = unpack_argb(g, rc_uvec_word(g, RC_FINAL_W, 3));   /* final_c1 */
    if (final_refs(f0, f1, 14u)) {
        a = rgb3(g, R[5]);
        b = rgb3(g, R[12]);
        if (ff & 0x40u) a = op2(g, SpvOpFSub, g->t_v3f, g->c_v3_1, a);
        if (ff & 0x20u) b = op2(g, SpvOpFSub, g->t_v3f, g->c_v3_1, b);
        sum = op2(g, SpvOpFAdd, g->t_v3f, a, b);
        if (ff & 0x80u)
            sum = ext3(g, GLSL_FClamp, g->t_v3f, sum, g->c_v3_0, g->c_v3_1);
        R[14] = mk4(g, ex(g, g->t_f32, sum, 0), ex(g, g->t_f32, sum, 1),
                    ex(g, g->t_f32, sum, 2), kf(g, 0.0f));
    }
    if (final_refs(f0, f1, 15u)) {
        E = read_rgb(g, R, f1 >> 24); F = read_rgb(g, R, f1 >> 16);
        ef = op2(g, SpvOpFMul, g->t_v3f, E, F);
        R[15] = mk4(g, ex(g, g->t_f32, ef, 0), ex(g, g->t_f32, ef, 1),
                    ex(g, g->t_f32, ef, 2), kf(g, 0.0f));
    }
    A = read_rgb(g, R, f0 >> 24); B = read_rgb(g, R, f0 >> 16);
    C = read_rgb(g, R, f0 >> 8);  D = read_rgb(g, R, f0);
    rgb = op2(g, SpvOpFAdd, g->t_v3f, D,
              op2(g, SpvOpFAdd, g->t_v3f,
                  op2(g, SpvOpFMul, g->t_v3f, C,
                      op2(g, SpvOpFSub, g->t_v3f, g->c_v3_1, A)),
                  op2(g, SpvOpFMul, g->t_v3f, B, A)));
    return mk4(g, ex(g, g->t_f32, rgb, 0), ex(g, g->t_f32, rgb, 1),
               ex(g, g->t_f32, rgb, 2), read_alpha(g, R, f1 >> 8));
}

/* rc_seen != 0: the combiner program, clamped to 0..1. */
static uint32_t combiner_col(Gen *g)
{
    uint32_t R[16], vtex[4], fogc, vfog, col, r12a;
    uint32_t s, k;

    for (k = 0; k < 16; k++)
        R[k] = g->c_v4_0;
    fogc = rc_vec4(g, RC_FOG_COLOR);
    vfog = ld(g, g->t_v4f, g->v_fog);
    R[3] = mk4(g, ex(g, g->t_f32, fogc, 0), ex(g, g->t_f32, fogc, 1),
               ex(g, g->t_f32, fogc, 2), ex(g, g->t_f32, vfog, 0));
    R[4] = ld(g, g->t_v4f, g->v_d0);
    R[5] = ld(g, g->t_v4f, g->v_d1);
    for (k = 0; k < 4; k++)
        vtex[k] = ld(g, g->t_v4f, g->v_tex[k]);
    for (k = 0; k < 4; k++)
        R[8 + k] = fetch_stage(g, k, (g->stage_program >> (5u * k)) & 31u, vtex);
    r12a = (g->stage_program & 31u) ? ex(g, g->t_f32, R[8], 3) : kf(g, 1.0f);
    R[12] = mk4(g, kf(g, 0.0f), kf(g, 0.0f), kf(g, 0.0f), r12a);
    for (s = 0; s < g->nstages; s++)
        emit_stage(g, R, s);
    col = (g->final0 || g->final1) ? final_colour(g, R) : R[12];
    return ext3(g, GLSL_FClamp, g->t_v4f, col, g->c_v4_0, g->c_v4_1);
}

/* rc_seen == 0: col = v_d0, times texture 0 when stage 0 is textured. */
static uint32_t plain_col(Gen *g)
{
    uint32_t col = ld(g, g->t_v4f, g->v_d0);
    uint32_t vtex0, uv, reg, tz, ra, ad, ra2;

    if ((g->stage_program & 31u) == 0u)
        return col;
    vtex0 = ld(g, g->t_v4f, g->v_tex[0]);
    uv = mk2(g, op2(g, SpvOpFMul, g->t_f32,
                    ex(g, g->t_f32, vtex0, 0), tex_scale(g, 0, 0)),
             op2(g, SpvOpFMul, g->t_f32,
                 ex(g, g->t_f32, vtex0, 1), tex_scale(g, 0, 1)));
    reg = sample(g, 0, uv);
    tz = tex_scale(g, 0, 2);
    ra = ex(g, g->t_f32, reg, 3);
    ad = ext2(g, GLSL_FMin, g->t_f32, op2(g, SpvOpFMul, g->t_f32, ra, kf(g, 2.0f)), kf(g, 1.0f));
    ra2 = sel(g, g->t_f32, op2(g, SpvOpFOrdLessThan, g->t_bool, tz, kf(g, -0.5f)), ad, ra);
    reg = mk4(g, ex(g, g->t_f32, reg, 0), ex(g, g->t_f32, reg, 1), ex(g, g->t_f32, reg, 2), ra2);
    return op2(g, SpvOpFMul, g->t_v4f, col, reg);
}

/* ---- control flow -------------------------------------------------------- */

/* if (cond) discard; */
static void kill_if(Gen *g, uint32_t cond)
{
    uint32_t then_l = new_id(&g->b), merge_l = new_id(&g->b);

    emit_op(&g->b, SpvOpSelectionMerge, 3); emit(&g->b, merge_l); emit(&g->b, 0);
    emit_op(&g->b, SpvOpBranchConditional, 4);
    emit(&g->b, cond); emit(&g->b, then_l); emit(&g->b, merge_l);
    emit_op(&g->b, SpvOpLabel, 2); emit(&g->b, then_l);
    emit_op(&g->b, SpvOpKill, 1);
    emit_op(&g->b, SpvOpLabel, 2); emit(&g->b, merge_l);
}

/* (pc.point_sprite & 2) != 0 && (v_gx < 0 || v_gx > 1) */
static uint32_t clip2d_cond(Gen *g)
{
    uint32_t bit = op2(g, SpvOpINotEqual, g->t_bool,
                       op2(g, SpvOpBitwiseAnd, g->t_u32, pc_u32(g, 3), u32c(g, 2)),
                       u32c(g, 0));
    uint32_t gx = ld(g, g->t_f32, g->v_gx);
    uint32_t oob = op2(g, SpvOpLogicalOr, g->t_bool,
                       op2(g, SpvOpFOrdLessThan, g->t_bool, gx, kf(g, 0.0f)),
                       op2(g, SpvOpFOrdGreaterThan, g->t_bool, gx, kf(g, 1.0f)));

    return op2(g, SpvOpLogicalAnd, g->t_bool, bit, oob);
}

/* The alpha test's discrete compare (a = floor(col.a * 255 + 0.5) vs ref). */
static void alpha_compare(Gen *g, uint32_t af, uint32_t c255, uint32_t r)
{
    uint32_t a = ext1(g, GLSL_Floor, g->t_f32,
                      op2(g, SpvOpFAdd, g->t_f32, c255, kf(g, 0.5f)));
    uint32_t pass = 0;

    switch (af) {
    case 0x201u: pass = op2(g, SpvOpFOrdLessThan, g->t_bool, a, r); break;
    case 0x202u: pass = op2(g, SpvOpFOrdEqual, g->t_bool, a, r); break;
    case 0x203u: pass = op2(g, SpvOpFOrdLessThanEqual, g->t_bool, a, r); break;
    case 0x204u: pass = op2(g, SpvOpFOrdGreaterThan, g->t_bool, a, r); break;
    case 0x205u: pass = op2(g, SpvOpFUnordNotEqual, g->t_bool, a, r); break;
    case 0x206u: pass = op2(g, SpvOpFOrdGreaterThanEqual, g->t_bool, a, r); break;
    default: break;
    }
    if (pass)
        kill_if(g, op1(g, SpvOpLogicalNot, g->t_bool, pass));
}

/* xbox.frag's alpha test, including the MSAA partial-coverage branch. */
static void alpha_test(Gen *g, uint32_t col)
{
    uint32_t af = g->alpha_func;
    uint32_t r, c255;

    if (af == 0u)
        return;
    r = op1(g, SpvOpConvertUToF, g->t_f32, pc_u32(g, 1));
    c255 = op2(g, SpvOpFMul, g->t_f32, ex(g, g->t_f32, col, 3), kf(g, 255.0f));
    if ((af == 0x204u || af == 0x206u) && !g->one_sample) {
        uint32_t ns = op2(g, SpvOpShiftRightLogical, g->t_u32, pc_u32(g, 3), u32c(g, 8));
        uint32_t nsf = op1(g, SpvOpConvertUToF, g->t_f32, ns);
        uint32_t has = op2(g, SpvOpFOrdGreaterThan, g->t_bool, nsf, kf(g, 1.0f));
        uint32_t cov_l = new_id(&g->b), plain_l = new_id(&g->b), merge_l = new_id(&g->b);
        uint32_t fw, den, q, cov, nc, sh, mmi, mp;

        emit_op(&g->b, SpvOpSelectionMerge, 3); emit(&g->b, merge_l); emit(&g->b, 0);
        emit_op(&g->b, SpvOpBranchConditional, 4);
        emit(&g->b, has); emit(&g->b, cov_l); emit(&g->b, plain_l);
        emit_op(&g->b, SpvOpLabel, 2); emit(&g->b, cov_l);
        fw = op1(g, SpvOpFwidth, g->t_f32, c255);
        den = ext2(g, GLSL_FMax, g->t_f32, fw, kf(g, 0.001f));
        q = op2(g, SpvOpFDiv, g->t_f32,
                op2(g, SpvOpFSub, g->t_f32, c255, r), den);
        cov = ext3(g, GLSL_FClamp, g->t_f32,
                   op2(g, SpvOpFAdd, g->t_f32, q, kf(g, 0.5f)),
                   kf(g, 0.0f), kf(g, 1.0f));
        nc = op1(g, SpvOpConvertFToU, g->t_u32,
                 op2(g, SpvOpFAdd, g->t_f32,
                     op2(g, SpvOpFMul, g->t_f32, cov, nsf), kf(g, 0.5f)));
        kill_if(g, op2(g, SpvOpIEqual, g->t_bool, nc, u32c(g, 0)));
        sh = op2(g, SpvOpShiftLeftLogical, g->t_u32, u32c(g, 1), nc);
        mmi = op1(g, SpvOpBitcast, g->t_i32,
                  op2(g, SpvOpISub, g->t_u32, sh, u32c(g, 1)));
        mp = chain1(g, g->p_mask_el, g->v_mask, i32c(g, 0));
        st(g, mp, mmi);
        emit_op(&g->b, SpvOpBranch, 2); emit(&g->b, merge_l);
        emit_op(&g->b, SpvOpLabel, 2); emit(&g->b, plain_l);
        alpha_compare(g, af, c255, r);
        emit_op(&g->b, SpvOpBranch, 2); emit(&g->b, merge_l);
        emit_op(&g->b, SpvOpLabel, 2); emit(&g->b, merge_l);
    } else {
        alpha_compare(g, af, c255, r);
    }
}

static void epilogue(Gen *g, uint32_t col)
{
    if (g->variants & FRAG_SPV_TAGS) {
        uint32_t ta = op2(g, SpvOpFDiv, g->t_f32,
                          op1(g, SpvOpConvertUToF, g->t_f32, pc_u32(g, 4)), kf(g, 255.0f));
        st(g, g->v_out_src1, col);
        st(g, g->v_out_color, mk4(g, ex(g, g->t_f32, col, 0), ex(g, g->t_f32, col, 1),
                                  ex(g, g->t_f32, col, 2), ta));
    } else {
        st(g, g->v_out_color, col);
    }
    if (g->variants & FRAG_SPV_WDEPTH) {
        uint32_t fc = ld(g, g->t_v4f, g->v_fragcoord);
        uint32_t d = op2(g, SpvOpFDiv, g->t_f32, pc_f32(g, 2), ex(g, g->t_f32, fc, 3));
        st(g, g->v_fragdepth, ext3(g, GLSL_FClamp, g->t_f32, d, kf(g, 0.0f), kf(g, 1.0f)));
    }
    emit_op(&g->b, SpvOpReturn, 1);
}

/* ---- module assembly ---------------------------------------------------- */

static void emit_var(Gen *g, uint32_t ptr_ty, uint32_t id, uint32_t sc)
{
    emit_op(&g->b, SpvOpVariable, 4);
    emit(&g->b, ptr_ty); emit(&g->b, id); emit(&g->b, sc);
}

static uint32_t const_u32(Gen *g, uint32_t v)
{
    uint32_t id = new_id(&g->b);

    emit_op(&g->b, SpvOpConstant, 4);
    emit(&g->b, g->t_u32); emit(&g->b, id); emit(&g->b, v);
    return id;
}

static uint32_t const_i32(Gen *g, uint32_t bits)
{
    uint32_t id = new_id(&g->b);

    emit_op(&g->b, SpvOpConstant, 4);
    emit(&g->b, g->t_i32); emit(&g->b, id); emit(&g->b, bits);
    return id;
}

static uint32_t const_f32(Gen *g, float f)
{
    uint32_t id = new_id(&g->b), bits;

    memcpy(&bits, &f, 4);
    emit_op(&g->b, SpvOpConstant, 4);
    emit(&g->b, g->t_f32); emit(&g->b, id); emit(&g->b, bits);
    return id;
}

static uint32_t const_vec(Gen *g, uint32_t ty, const uint32_t *c, uint32_t n)
{
    uint32_t id = new_id(&g->b), i;

    emit_op(&g->b, SpvOpConstantComposite, (uint16_t)(3 + n));
    emit(&g->b, ty); emit(&g->b, id);
    for (i = 0; i < n; i++)
        emit(&g->b, c[i]);
    return id;
}

static uint32_t *compile_module(const uint32_t *w, unsigned variants, size_t *words_out)
{
    Gen G, *g = &G;
    uint32_t i, iface[24];
    int ni = 0, rc, pcoord;
    uint32_t lbl;

    memset(g, 0, sizeof *g);
    g->b.next_id = 1;
    g->w = w;
    g->variants = variants;
    g->one_sample = (variants & FRAG_SPV_ONE_SAMPLE) != 0;
    if (w[0] != 1u)
        return NULL;
    g->rc_seen = w[37];
    g->control = w[35];
    g->flags = g->control >> 8;
    g->nstages = g->control & 255u;
    if (g->nstages > 8u)
        g->nstages = 8u;
    g->stage_program = w[36];
    g->alpha_func = w[38];
    g->final0 = w[33];
    g->final1 = w[34];
    rc = g->rc_seen != 0;
    pcoord = rc && (((g->stage_program >> 15) & 31u) != 0u);

    for (i = 0; i < 5; i++)
        emit(&g->b, 0);                         /* header, patched at the end */

    /* Ids first: decorations and the entry point name them before they are
     * defined. */
    g->main_id = new_id(&g->b);
    g->v_d0 = new_id(&g->b);
    g->v_d1 = rc ? new_id(&g->b) : 0;
    g->v_fog = rc ? new_id(&g->b) : 0;
    for (i = 0; i < 4; i++)
        g->v_tex[i] = (i == 0 ? (rc || (g->stage_program & 31u) != 0u) : rc) ? new_id(&g->b) : 0;
    g->v_gx = new_id(&g->b);
    g->v_pointcoord = pcoord ? new_id(&g->b) : 0;
    g->v_fragcoord = (variants & FRAG_SPV_WDEPTH) ? new_id(&g->b) : 0;
    g->v_out_color = new_id(&g->b);
    g->v_out_src1 = (variants & FRAG_SPV_TAGS) ? new_id(&g->b) : 0;
    g->v_fragdepth = (variants & FRAG_SPV_WDEPTH) ? new_id(&g->b) : 0;
    g->v_mask = new_id(&g->b);
    g->v_samp = new_id(&g->b);
    g->v_rc = new_id(&g->b);
    g->v_pc = new_id(&g->b);

    g->t_void = new_id(&g->b); g->t_bool = new_id(&g->b);
    g->t_u32 = new_id(&g->b); g->t_i32 = new_id(&g->b); g->t_f32 = new_id(&g->b);
    g->t_v2f = new_id(&g->b); g->t_v3f = new_id(&g->b);
    g->t_v4f = new_id(&g->b); g->t_v4u = new_id(&g->b);
    g->t_bvec3 = new_id(&g->b); g->t_bvec4 = new_id(&g->b);
    g->t_img = new_id(&g->b); g->t_sampimg = new_id(&g->b); g->t_samparr = new_id(&g->b);
    g->t_uv4x2 = new_id(&g->b); g->t_texscale = new_id(&g->b);
    g->t_rc = new_id(&g->b); g->t_pc = new_id(&g->b);
    g->t_mask = new_id(&g->b); g->t_fn = new_id(&g->b);
    g->p_in_v4f = new_id(&g->b); g->p_in_f32 = new_id(&g->b); g->p_in_v2f = new_id(&g->b);
    g->p_out_v4f = new_id(&g->b); g->p_out_f32 = new_id(&g->b); g->p_out_i32 = new_id(&g->b);
    g->p_samparr = new_id(&g->b); g->p_sampimg = new_id(&g->b);
    g->p_rc = new_id(&g->b); g->p_rc_u32 = new_id(&g->b);
    g->p_rc_v4f = new_id(&g->b); g->p_rc_f32 = new_id(&g->b);
    g->p_pc = new_id(&g->b); g->p_pc_u32 = new_id(&g->b); g->p_pc_f32 = new_id(&g->b);
    g->p_mask = new_id(&g->b); g->p_mask_el = new_id(&g->b);

    emit_op(&g->b, SpvOpCapability, 2); emit(&g->b, 1);       /* Shader */
    g->glsl = new_id(&g->b);
    emit_op(&g->b, SpvOpExtInstImport, 6);
    emit(&g->b, g->glsl); emit_str(&g->b, "GLSL.std.450");
    emit_op(&g->b, SpvOpMemoryModel, 3); emit(&g->b, 0); emit(&g->b, 1);

    iface[ni++] = g->v_d0;
    if (g->v_d1) iface[ni++] = g->v_d1;
    if (g->v_fog) iface[ni++] = g->v_fog;
    for (i = 0; i < 4; i++)
        if (g->v_tex[i]) iface[ni++] = g->v_tex[i];
    iface[ni++] = g->v_gx;
    if (g->v_pointcoord) iface[ni++] = g->v_pointcoord;
    if (g->v_fragcoord) iface[ni++] = g->v_fragcoord;
    iface[ni++] = g->v_out_color;
    if (g->v_out_src1) iface[ni++] = g->v_out_src1;
    if (g->v_fragdepth) iface[ni++] = g->v_fragdepth;
    if (!g->one_sample) iface[ni++] = g->v_mask;
    emit_op(&g->b, SpvOpEntryPoint, (uint16_t)(5 + ni));
    emit(&g->b, 4 /* Fragment */); emit(&g->b, g->main_id);
    emit_str(&g->b, "main");
    for (i = 0; i < (uint32_t)ni; i++)
        emit(&g->b, iface[i]);
    emit_op(&g->b, SpvOpExecutionMode, 3);
    emit(&g->b, g->main_id); emit(&g->b, EM_OriginUpperLeft);
    if (g->v_fragdepth) {
        emit_op(&g->b, SpvOpExecutionMode, 3);
        emit(&g->b, g->main_id); emit(&g->b, EM_DepthReplacing);
    }

    /* decorations */
    {
        static const uint32_t rc_off[11] = {0, 32, 64, 96, 128, 160, 192, 208, 224, 240, 304};
        static const uint32_t pc_off[5] = {64, 68, 72, 76, 80};

        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_d0); emit(&g->b, Dec_Location); emit(&g->b, 0);
        if (g->v_d1) { emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_d1); emit(&g->b, Dec_Location); emit(&g->b, 1); }
        if (g->v_fog) { emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_fog); emit(&g->b, Dec_Location); emit(&g->b, 2); }
        for (i = 0; i < 4; i++)
            if (g->v_tex[i]) {
                emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_tex[i]);
                emit(&g->b, Dec_Location); emit(&g->b, 3 + i);
            }
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_gx); emit(&g->b, Dec_Location); emit(&g->b, 7);
        if (g->v_pointcoord) { emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_pointcoord); emit(&g->b, Dec_BuiltIn); emit(&g->b, BI_PointCoord); }
        if (g->v_fragcoord) { emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_fragcoord); emit(&g->b, Dec_BuiltIn); emit(&g->b, BI_FragCoord); }
        if (g->v_fragdepth) { emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_fragdepth); emit(&g->b, Dec_BuiltIn); emit(&g->b, BI_FragDepth); }
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_out_color); emit(&g->b, Dec_Location); emit(&g->b, 0);
        if (g->v_out_src1) {
            emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_out_src1); emit(&g->b, Dec_Location); emit(&g->b, 0);
            emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_out_src1); emit(&g->b, Dec_Index); emit(&g->b, 1);
        }
        if (!g->one_sample) { emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_mask); emit(&g->b, Dec_BuiltIn); emit(&g->b, BI_SampleMask); }
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_samp); emit(&g->b, Dec_DescriptorSet); emit(&g->b, 0);
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_samp); emit(&g->b, Dec_Binding); emit(&g->b, 0);
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_rc); emit(&g->b, Dec_DescriptorSet); emit(&g->b, 0);
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->v_rc); emit(&g->b, Dec_Binding); emit(&g->b, 4);
        emit_op(&g->b, SpvOpDecorate, 3); emit(&g->b, g->t_rc); emit(&g->b, Dec_Block);
        for (i = 0; i < 11; i++) {
            emit_op(&g->b, SpvOpMemberDecorate, 5); emit(&g->b, g->t_rc);
            emit(&g->b, i); emit(&g->b, Dec_Offset); emit(&g->b, rc_off[i]);
        }
        emit_op(&g->b, SpvOpDecorate, 3); emit(&g->b, g->t_pc); emit(&g->b, Dec_Block);
        for (i = 0; i < 5; i++) {
            emit_op(&g->b, SpvOpMemberDecorate, 5); emit(&g->b, g->t_pc);
            emit(&g->b, i); emit(&g->b, Dec_Offset); emit(&g->b, pc_off[i]);
        }
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->t_uv4x2); emit(&g->b, Dec_ArrayStride); emit(&g->b, 16);
        emit_op(&g->b, SpvOpDecorate, 4); emit(&g->b, g->t_texscale); emit(&g->b, Dec_ArrayStride); emit(&g->b, 16);
    }

    /* types: scalars and vectors */
    emit_op(&g->b, SpvOpTypeVoid, 2); emit(&g->b, g->t_void);
    emit_op(&g->b, SpvOpTypeBool, 2); emit(&g->b, g->t_bool);
    emit_op(&g->b, SpvOpTypeInt, 4); emit(&g->b, g->t_i32); emit(&g->b, 32); emit(&g->b, 1);
    emit_op(&g->b, SpvOpTypeInt, 4); emit(&g->b, g->t_u32); emit(&g->b, 32); emit(&g->b, 0);
    emit_op(&g->b, SpvOpTypeFloat, 3); emit(&g->b, g->t_f32); emit(&g->b, 32);
    emit_op(&g->b, SpvOpTypeVector, 4); emit(&g->b, g->t_v2f); emit(&g->b, g->t_f32); emit(&g->b, 2);
    emit_op(&g->b, SpvOpTypeVector, 4); emit(&g->b, g->t_v3f); emit(&g->b, g->t_f32); emit(&g->b, 3);
    emit_op(&g->b, SpvOpTypeVector, 4); emit(&g->b, g->t_v4f); emit(&g->b, g->t_f32); emit(&g->b, 4);
    emit_op(&g->b, SpvOpTypeVector, 4); emit(&g->b, g->t_v4u); emit(&g->b, g->t_u32); emit(&g->b, 4);
    emit_op(&g->b, SpvOpTypeVector, 4); emit(&g->b, g->t_bvec3); emit(&g->b, g->t_bool); emit(&g->b, 3);
    emit_op(&g->b, SpvOpTypeVector, 4); emit(&g->b, g->t_bvec4); emit(&g->b, g->t_bool); emit(&g->b, 4);

    /* integer constants (some are array lengths: before the array types) */
    for (i = 0; i < 16; i++)
        g->c_u[i] = const_u32(g, i);
    g->c_u16 = const_u32(g, 16);
    g->c_u24 = const_u32(g, 24);
    g->c_u255 = const_u32(g, 255);
    for (i = 0; i < 16; i++)
        g->c_i[i] = const_i32(g, i);
    g->c_im1 = const_i32(g, 0xFFFFFFFFu);

    /* float constants and the vector constants the body shares */
    for (i = 0; i < (uint32_t)N_FC; i++)
        g->fc[i] = const_f32(g, kFc[i]);
    {
        uint32_t z = kf(g, 0.0f), o = kf(g, 1.0f);
        uint32_t c3z[3] = {z, z, z}, c3o[3] = {o, o, o};
        uint32_t c4z[4] = {z, z, z, z}, c4o[4] = {o, o, o, o}, c4w[4] = {z, z, z, o};

        g->c_v3_0 = const_vec(g, g->t_v3f, c3z, 3);
        g->c_v3_1 = const_vec(g, g->t_v3f, c3o, 3);
        g->c_v4_0 = const_vec(g, g->t_v4f, c4z, 4);
        g->c_v4_1 = const_vec(g, g->t_v4f, c4o, 4);
        g->c_v4_01 = const_vec(g, g->t_v4f, c4w, 4);
        {
            uint32_t h = kf(g, 0.5f), t2 = kf(g, 2.0f), t4 = kf(g, 4.0f), m1 = kf(g, -1.0f);
            uint32_t a3[3] = {h, h, h}, b3[3] = {t2, t2, t2};
            uint32_t c3[3] = {t4, t4, t4}, d3[3] = {m1, m1, m1};

            g->c_v3_05 = const_vec(g, g->t_v3f, a3, 3);
            g->c_v3_2 = const_vec(g, g->t_v3f, b3, 3);
            g->c_v3_4 = const_vec(g, g->t_v3f, c3, 3);
            g->c_v3_m1 = const_vec(g, g->t_v3f, d3, 3);
        }
    }

    /* arrays, image types, structs */
    emit_op(&g->b, SpvOpTypeImage, 9);
    emit(&g->b, g->t_img); emit(&g->b, g->t_f32);
    emit(&g->b, 1 /* 2D */); emit(&g->b, 0); emit(&g->b, 0); emit(&g->b, 0);
    emit(&g->b, 1 /* sampled */); emit(&g->b, 0 /* Unknown */);
    emit_op(&g->b, SpvOpTypeSampledImage, 3); emit(&g->b, g->t_sampimg); emit(&g->b, g->t_img);
    emit_op(&g->b, SpvOpTypeArray, 4); emit(&g->b, g->t_samparr); emit(&g->b, g->t_sampimg); emit(&g->b, g->c_u[4]);
    emit_op(&g->b, SpvOpTypeArray, 4); emit(&g->b, g->t_uv4x2); emit(&g->b, g->t_v4u); emit(&g->b, g->c_u[2]);
    emit_op(&g->b, SpvOpTypeArray, 4); emit(&g->b, g->t_texscale); emit(&g->b, g->t_v4f); emit(&g->b, g->c_u[4]);
    emit_op(&g->b, SpvOpTypeStruct, 2 + 11);
    emit(&g->b, g->t_rc);
    for (i = 0; i < 6; i++) emit(&g->b, g->t_uv4x2);     /* color/alpha icw/ocw, factor0, factor1 */
    emit(&g->b, g->t_v4u);                               /* final_w */
    emit(&g->b, g->t_v4u);                               /* misc */
    emit(&g->b, g->t_v4f);                               /* fog_color */
    emit(&g->b, g->t_texscale);                          /* tex_scale */
    emit(&g->b, g->t_v4f);                               /* fog_param */
    emit_op(&g->b, SpvOpTypeStruct, 2 + 5);
    emit(&g->b, g->t_pc);
    emit(&g->b, g->t_u32); emit(&g->b, g->t_u32); emit(&g->b, g->t_f32);
    emit(&g->b, g->t_u32); emit(&g->b, g->t_u32);
    if (!g->one_sample) { emit_op(&g->b, SpvOpTypeArray, 4); emit(&g->b, g->t_mask); emit(&g->b, g->t_i32); emit(&g->b, g->c_u[1]); }

    /* pointer types */
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_in_v4f); emit(&g->b, SC_Input); emit(&g->b, g->t_v4f);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_in_f32); emit(&g->b, SC_Input); emit(&g->b, g->t_f32);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_in_v2f); emit(&g->b, SC_Input); emit(&g->b, g->t_v2f);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_out_v4f); emit(&g->b, SC_Output); emit(&g->b, g->t_v4f);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_out_f32); emit(&g->b, SC_Output); emit(&g->b, g->t_f32);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_out_i32); emit(&g->b, SC_Output); emit(&g->b, g->t_i32);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_samparr); emit(&g->b, SC_UniformConstant); emit(&g->b, g->t_samparr);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_sampimg); emit(&g->b, SC_UniformConstant); emit(&g->b, g->t_sampimg);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_rc); emit(&g->b, SC_Uniform); emit(&g->b, g->t_rc);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_rc_u32); emit(&g->b, SC_Uniform); emit(&g->b, g->t_u32);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_rc_v4f); emit(&g->b, SC_Uniform); emit(&g->b, g->t_v4f);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_rc_f32); emit(&g->b, SC_Uniform); emit(&g->b, g->t_f32);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_pc); emit(&g->b, SC_PushConstant); emit(&g->b, g->t_pc);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_pc_u32); emit(&g->b, SC_PushConstant); emit(&g->b, g->t_u32);
    emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_pc_f32); emit(&g->b, SC_PushConstant); emit(&g->b, g->t_f32);
    if (!g->one_sample) {
        emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_mask); emit(&g->b, SC_Output); emit(&g->b, g->t_mask);
        emit_op(&g->b, SpvOpTypePointer, 4); emit(&g->b, g->p_mask_el); emit(&g->b, SC_Output); emit(&g->b, g->t_i32);
    }
    emit_op(&g->b, SpvOpTypeFunction, 3); emit(&g->b, g->t_fn); emit(&g->b, g->t_void);

    /* global variables */
    emit_var(g, g->p_in_v4f, g->v_d0, SC_Input);
    if (g->v_d1) emit_var(g, g->p_in_v4f, g->v_d1, SC_Input);
    if (g->v_fog) emit_var(g, g->p_in_v4f, g->v_fog, SC_Input);
    for (i = 0; i < 4; i++)
        if (g->v_tex[i]) emit_var(g, g->p_in_v4f, g->v_tex[i], SC_Input);
    emit_var(g, g->p_in_f32, g->v_gx, SC_Input);
    if (g->v_pointcoord) emit_var(g, g->p_in_v2f, g->v_pointcoord, SC_Input);
    if (g->v_fragcoord) emit_var(g, g->p_in_v4f, g->v_fragcoord, SC_Input);
    emit_var(g, g->p_out_v4f, g->v_out_color, SC_Output);
    if (g->v_out_src1) emit_var(g, g->p_out_v4f, g->v_out_src1, SC_Output);
    if (g->v_fragdepth) emit_var(g, g->p_out_f32, g->v_fragdepth, SC_Output);
    if (!g->one_sample) emit_var(g, g->p_mask, g->v_mask, SC_Output);
    emit_var(g, g->p_samparr, g->v_samp, SC_UniformConstant);
    emit_var(g, g->p_rc, g->v_rc, SC_Uniform);
    emit_var(g, g->p_pc, g->v_pc, SC_PushConstant);

    /* main() */
    emit_op(&g->b, SpvOpFunction, 5);
    emit(&g->b, g->t_void); emit(&g->b, g->main_id); emit(&g->b, 0); emit(&g->b, g->t_fn);
    lbl = new_id(&g->b);
    emit_op(&g->b, SpvOpLabel, 2); emit(&g->b, lbl);

    {
        uint32_t col;

        if (!g->one_sample)
            st(g, chain1(g, g->p_mask_el, g->v_mask, i32c(g, 0)), i32c(g, -1));
        kill_if(g, clip2d_cond(g));
        col = rc ? combiner_col(g) : plain_col(g);
        alpha_test(g, col);
        epilogue(g, col);
    }
    emit_op(&g->b, SpvOpFunctionEnd, 1);

    if (g->b.oom) {
        free(g->b.w);
        return NULL;
    }
    g->b.w[0] = 0x07230203u;
    g->b.w[1] = 0x00010000u;
    g->b.w[2] = 0u;
    g->b.w[3] = g->b.next_id;
    g->b.w[4] = 0u;
    *words_out = g->b.len;
    return g->b.w;
}

uint32_t *frag_spv_compile(const uint32_t *w, unsigned variants, size_t *words_out)
{
    if (words_out)
        *words_out = 0;
    if (!w || !words_out)
        return NULL;
    return compile_module(w, variants, words_out);
}
