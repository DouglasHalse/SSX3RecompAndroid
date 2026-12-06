/* Native SPIR-V 1.0 vertex shader compiler for NV2A vertex programs.
 * Unrolls the program into straight-line SSA operations on individual
 * register variables so mobile TBDR GPUs (Adreno) do not spill R[13]+O[13]
 * or fetch instructions from an SSBO in a loop per vertex. */
#include "vsh_spv.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t *w;
    size_t len, cap;
    uint32_t next_id;
} SpvBuf;

static int spv_reserve(SpvBuf *b, size_t extra)
{
    if (b->len + extra <= b->cap)
        return 1;
    size_t ncap = b->cap ? b->cap * 2 : 1024;
    while (ncap < b->len + extra)
        ncap *= 2;
    uint32_t *nw = (uint32_t *)realloc(b->w, ncap * sizeof(uint32_t));
    if (!nw)
        return 0;
    b->w = nw;
    b->cap = ncap;
    return 1;
}

static void emit(SpvBuf *b, uint32_t word)
{
    if (spv_reserve(b, 1))
        b->w[b->len++] = word;
}

static void emit_op(SpvBuf *b, uint16_t op, uint16_t wc)
{
    emit(b, ((uint32_t)wc << 16) | op);
}

static void emit_str(SpvBuf *b, const char *s)
{
    size_t n = strlen(s) + 1;
    size_t words = (n + 3) / 4;
    for (size_t i = 0; i < words; i++) {
        uint32_t w = 0;
        for (size_t k = 0; k < 4; k++) {
            size_t idx = i * 4 + k;
            if (idx < n)
                w |= (uint32_t)(uint8_t)s[idx] << (k * 8);
        }
        emit(b, w);
    }
}

static uint32_t new_id(SpvBuf *b) { return b->next_id++; }

/* SPIR-V 1.0 opcodes */
enum {
    SpvOpNop = 0,
    SpvOpExtInstImport = 11,
    SpvOpExtInst = 12,
    SpvOpMemoryModel = 14,
    SpvOpEntryPoint = 15,
    SpvOpCapability = 17,
    SpvOpTypeVoid = 19,
    SpvOpTypeBool = 20,
    SpvOpTypeInt = 21,
    SpvOpTypeFloat = 22,
    SpvOpTypeVector = 23,
    SpvOpTypeRuntimeArray = 29,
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
    SpvOpVectorExtractDynamic = 77,
    SpvOpVectorShuffle = 79,
    SpvOpCompositeConstruct = 80,
    SpvOpCompositeExtract = 81,
    SpvOpConvertFToS = 110,
    SpvOpConvertSToF = 111,
    SpvOpBitcast = 124,
    SpvOpFNegate = 127,
    SpvOpIAdd = 128,
    SpvOpFAdd = 129,
    SpvOpFSub = 131,
    SpvOpIMul = 132,
    SpvOpFMul = 133,
    SpvOpFDiv = 136,
    SpvOpVectorTimesScalar = 142,
    SpvOpDot = 148,
    SpvOpSelect = 169,
    SpvOpIEqual = 170,
    SpvOpSLessThan = 177,
    SpvOpSGreaterThanEqual = 175,
    SpvOpFOrdEqual = 180,
    SpvOpFUnordNotEqual = 183,
    SpvOpFOrdLessThan = 184,
    SpvOpFOrdGreaterThan = 186,
    SpvOpFOrdGreaterThanEqual = 190,
    SpvOpIsNan = 156,
    SpvOpLogicalOr = 166,
    SpvOpLogicalAnd = 167,
    SpvOpLabel = 248,
    SpvOpReturn = 253,
};

/* Storage classes & decorations */
enum {
    SC_Uniform = 2,
    SC_Input = 1,
    SC_Output = 3,
    SC_Function = 7,
    SC_PushConstant = 9,
};

enum {
    Dec_Block = 2,
    Dec_BufferBlock = 3,
    Dec_ArrayStride = 6,
    Dec_BuiltIn = 11,
    Dec_NonWritable = 24,
    Dec_Location = 30,
    Dec_Binding = 33,
    Dec_DescriptorSet = 34,
    Dec_Offset = 35,
};

enum {
    BI_Position = 0,
    BI_PointSize = 1,
    BI_VertexIndex = 42,
};

/* GLSL.std.450 extended instructions */
enum {
    GLSL_FAbs = 4,
    GLSL_Floor = 8,
    GLSL_Pow = 26,
    GLSL_Exp2 = 29,
    GLSL_Log2 = 30,
    GLSL_InverseSqrt = 32,
    GLSL_FMin = 37,
    GLSL_FMax = 40,
    GLSL_FClamp = 43,
};

typedef struct {
    SpvBuf b;
    uint32_t glsl_ext;
    /* Types */
    uint32_t t_void, t_bool, t_u32, t_i32, t_f32, t_vec2, t_vec4, t_bvec4;
    uint32_t t_rtarr_vec4, t_ssbo, t_pc;
    uint32_t ptr_in_i32, ptr_out_vec4, ptr_out_f32, ptr_fn_vec4, ptr_fn_i32;
    uint32_t ptr_ssbo, ptr_ssbo_vec4, ptr_pc, ptr_pc_vec2, ptr_pc_f32, ptr_pc_u32;
    /* Constants */
    uint32_t c_f0, c_f1, c_f2, c_f05, c_fm1, c_f64, c_f_127, c_f_p127;
    uint32_t c_f_tiny, c_f_huge, c_f_ninf, c_f_pinf, c_f_001, c_f_999, c_f_15, c_f_16, c_f_32;
    uint32_t c_u0, c_u1, c_u2, c_u3, c_u4, c_u5, c_u6, c_u7, c_u8, c_u9, c_u10, c_u11, c_u12, c_u13, c_u14, c_u15;
    uint32_t c_i0, c_i192;
    uint32_t c_vec4_0, c_vec4_1, c_vec4_w1;
    uint32_t c_f_800, c_f_801, c_f_802, c_f_803, c_f_804;
    /* Variables */
    uint32_t v_gl_Position, v_gl_PointSize, v_gl_VertexIndex;
    uint32_t v_d0, v_d1, v_fog, v_tex[4], v_gx;
    uint32_t v_ssbo, v_pc;
    uint32_t v_R[13], v_O[13], v_a0;
    /* Cached per-vertex inputs / PC loads */
    uint32_t id_vbase, id_const_base;
} EmitCtx;

static uint32_t f32_bits(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }

static uint32_t op1(EmitCtx *e, uint16_t op, uint32_t type, uint32_t a)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, op, 4); emit(&e->b, type); emit(&e->b, id); emit(&e->b, a);
    return id;
}

static uint32_t op2(EmitCtx *e, uint16_t op, uint32_t type, uint32_t a, uint32_t b)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, op, 5); emit(&e->b, type); emit(&e->b, id); emit(&e->b, a); emit(&e->b, b);
    return id;
}

static uint32_t op3(EmitCtx *e, uint16_t op, uint32_t type, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, op, 6); emit(&e->b, type); emit(&e->b, id);
    emit(&e->b, a); emit(&e->b, b); emit(&e->b, c);
    return id;
}

static uint32_t ext1(EmitCtx *e, uint32_t inst, uint32_t type, uint32_t a)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpExtInst, 6);
    emit(&e->b, type); emit(&e->b, id); emit(&e->b, e->glsl_ext); emit(&e->b, inst); emit(&e->b, a);
    return id;
}

static uint32_t ext2(EmitCtx *e, uint32_t inst, uint32_t type, uint32_t a, uint32_t b)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpExtInst, 7);
    emit(&e->b, type); emit(&e->b, id); emit(&e->b, e->glsl_ext); emit(&e->b, inst);
    emit(&e->b, a); emit(&e->b, b);
    return id;
}

static uint32_t ext3(EmitCtx *e, uint32_t inst, uint32_t type, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpExtInst, 8);
    emit(&e->b, type); emit(&e->b, id); emit(&e->b, e->glsl_ext); emit(&e->b, inst);
    emit(&e->b, a); emit(&e->b, b); emit(&e->b, c);
    return id;
}

static uint32_t load_v(EmitCtx *e, uint32_t type, uint32_t ptr)
{
    return op1(e, SpvOpLoad, type, ptr);
}

static void store_v(EmitCtx *e, uint32_t ptr, uint32_t val)
{
    emit_op(&e->b, SpvOpStore, 3); emit(&e->b, ptr); emit(&e->b, val);
}

static uint32_t ac1(EmitCtx *e, uint32_t ptr_type, uint32_t base, uint32_t idx)
{
    return op2(e, SpvOpAccessChain, ptr_type, base, idx);
}

static uint32_t ac2(EmitCtx *e, uint32_t ptr_type, uint32_t base, uint32_t i0, uint32_t i1)
{
    return op3(e, SpvOpAccessChain, ptr_type, base, i0, i1);
}

static uint32_t extract_f(EmitCtx *e, uint32_t vec, uint32_t idx)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpCompositeExtract, 5);
    emit(&e->b, e->t_f32); emit(&e->b, id); emit(&e->b, vec); emit(&e->b, idx);
    return id;
}

static uint32_t splat4(EmitCtx *e, uint32_t f)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpCompositeConstruct, 7);
    emit(&e->b, e->t_vec4); emit(&e->b, id);
    emit(&e->b, f); emit(&e->b, f); emit(&e->b, f); emit(&e->b, f);
    return id;
}

static uint32_t vec4_of(EmitCtx *e, uint32_t x, uint32_t y, uint32_t z, uint32_t w)
{
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpCompositeConstruct, 7);
    emit(&e->b, e->t_vec4); emit(&e->b, id);
    emit(&e->b, x); emit(&e->b, y); emit(&e->b, z); emit(&e->b, w);
    return id;
}

static uint32_t swizzle4(EmitCtx *e, uint32_t vec, uint32_t sx, uint32_t sy, uint32_t sz, uint32_t sw)
{
    if (sx == 0 && sy == 1 && sz == 2 && sw == 3)
        return vec;
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpVectorShuffle, 9);
    emit(&e->b, e->t_vec4); emit(&e->b, id); emit(&e->b, vec); emit(&e->b, vec);
    emit(&e->b, sx); emit(&e->b, sy); emit(&e->b, sz); emit(&e->b, sw);
    return id;
}

static uint32_t load_ssbo_vec4(EmitCtx *e, uint32_t idx_u32)
{
    uint32_t p = ac2(e, e->ptr_ssbo_vec4, e->v_ssbo, e->c_u0, idx_u32);
    return load_v(e, e->t_vec4, p);
}

static uint32_t pc_u32(EmitCtx *e, uint32_t field_idx)
{
    return load_v(e, e->t_u32, ac1(e, e->ptr_pc_u32, e->v_pc, field_idx));
}

static uint32_t pc_f32(EmitCtx *e, uint32_t field_idx)
{
    return load_v(e, e->t_f32, ac1(e, e->ptr_pc_f32, e->v_pc, field_idx));
}

static uint32_t emit_src(EmitCtx *e, uint32_t w, const uint32_t *u_consts, const uint32_t *c_u_arr, const uint32_t *c_i_arr)
{
    uint32_t mux = w & 3u;
    uint32_t s;
    if (mux == 1u) {
        uint32_t r = (w >> 2) & 15u;
        s = r <= 12u ? load_v(e, e->t_vec4, e->v_R[r]) : e->c_vec4_0;
    } else if (mux == 2u) {
        uint32_t attr = (w >> 6) & 15u;
        uint32_t idx = attr ? op2(e, SpvOpIAdd, e->t_u32, e->id_vbase, u_consts[attr]) : e->id_vbase;
        s = load_ssbo_vec4(e, idx);
    } else {
        uint32_t cidx = (w >> 20) & 255u;
        uint32_t rel = (w >> 11) & 1u;
        if (!rel) {
            if (cidx >= 192u) cidx = 0u;
            uint32_t cid = c_u_arr[cidx];
            uint32_t idx = cidx ? op2(e, SpvOpIAdd, e->t_u32, e->id_const_base, cid) : e->id_const_base;
            s = load_ssbo_vec4(e, idx);
        } else {
            uint32_t cid = c_i_arr[cidx];
            uint32_t a0 = load_v(e, e->t_i32, e->v_a0);
            uint32_t ci = op2(e, SpvOpIAdd, e->t_i32, cid, a0);
            uint32_t lt0 = op2(e, SpvOpSLessThan, e->t_bool, ci, e->c_i0);
            uint32_t ge192 = op2(e, SpvOpSGreaterThanEqual, e->t_bool, ci, e->c_i192);
            uint32_t oob = op2(e, SpvOpLogicalOr, e->t_bool, lt0, ge192);
            ci = op3(e, SpvOpSelect, e->t_i32, oob, e->c_i0, ci);
            uint32_t ci_u = op1(e, SpvOpBitcast, e->t_u32, ci);
            uint32_t idx = op2(e, SpvOpIAdd, e->t_u32, e->id_const_base, ci_u);
            s = load_ssbo_vec4(e, idx);
        }
    }
    s = swizzle4(e, s, (w >> 12) & 3u, (w >> 14) & 3u, (w >> 16) & 3u, (w >> 18) & 3u);
    if ((w >> 10) & 1u)
        s = op1(e, SpvOpFNegate, e->t_vec4, s);
    return s;
}

static void emit_masked_store(EmitCtx *e, uint32_t ptr, uint32_t val, uint32_t m)
{
    if (m == 15u) {
        store_v(e, ptr, val);
        return;
    }
    if (m == 0u)
        return;
    uint32_t cur = load_v(e, e->t_vec4, ptr);
    uint32_t id = new_id(&e->b);
    emit_op(&e->b, SpvOpVectorShuffle, 9);
    emit(&e->b, e->t_vec4); emit(&e->b, id); emit(&e->b, cur); emit(&e->b, val);
    emit(&e->b, (m & 8u) ? 4u : 0u);
    emit(&e->b, (m & 4u) ? 5u : 1u);
    emit(&e->b, (m & 2u) ? 6u : 2u);
    emit(&e->b, (m & 1u) ? 7u : 3u);
    store_v(e, ptr, id);
}

static uint32_t emit_mac(EmitCtx *e, uint32_t op, uint32_t a, uint32_t b, uint32_t c)
{
    switch (op) {
    case 1u: return a;
    case 2u: return op2(e, SpvOpFMul, e->t_vec4, a, b);
    case 3u: return op2(e, SpvOpFAdd, e->t_vec4, a, c);
    case 4u: return op2(e, SpvOpFAdd, e->t_vec4, op2(e, SpvOpFMul, e->t_vec4, a, b), c);
    case 5u: {
        uint32_t a3 = swizzle4(e, a, 0, 1, 2, 0), b3 = swizzle4(e, b, 0, 1, 2, 0);
        uint32_t ax = extract_f(e, a3, 0), ay = extract_f(e, a3, 1), az = extract_f(e, a3, 2);
        uint32_t bx = extract_f(e, b3, 0), by = extract_f(e, b3, 1), bz = extract_f(e, b3, 2);
        uint32_t d = op2(e, SpvOpFAdd, e->t_f32,
                         op2(e, SpvOpFAdd, e->t_f32,
                             op2(e, SpvOpFMul, e->t_f32, ax, bx),
                             op2(e, SpvOpFMul, e->t_f32, ay, by)),
                         op2(e, SpvOpFMul, e->t_f32, az, bz));
        return splat4(e, d);
    }
    case 6u: {
        uint32_t ax = extract_f(e, a, 0), ay = extract_f(e, a, 1), az = extract_f(e, a, 2);
        uint32_t bx = extract_f(e, b, 0), by = extract_f(e, b, 1), bz = extract_f(e, b, 2);
        uint32_t bw = extract_f(e, b, 3);
        uint32_t d = op2(e, SpvOpFAdd, e->t_f32,
                         op2(e, SpvOpFAdd, e->t_f32,
                             op2(e, SpvOpFMul, e->t_f32, ax, bx),
                             op2(e, SpvOpFMul, e->t_f32, ay, by)),
                         op2(e, SpvOpFAdd, e->t_f32,
                             op2(e, SpvOpFMul, e->t_f32, az, bz), bw));
        return splat4(e, d);
    }
    case 7u: return splat4(e, op2(e, SpvOpDot, e->t_f32, a, b));
    case 8u: {
        uint32_t ay = extract_f(e, a, 1), by = extract_f(e, b, 1);
        uint32_t az = extract_f(e, a, 2), bw = extract_f(e, b, 3);
        return vec4_of(e, e->c_f1, op2(e, SpvOpFMul, e->t_f32, ay, by), az, bw);
    }
    case 9u: return ext2(e, GLSL_FMin, e->t_vec4, a, b);
    case 10u: {
        uint32_t ge = op2(e, SpvOpFOrdGreaterThanEqual, e->t_bvec4, a, b);
        return op3(e, SpvOpSelect, e->t_vec4, ge, a, b);
    }
    case 11u: {
        uint32_t lt = op2(e, SpvOpFOrdLessThan, e->t_bvec4, a, b);
        return op3(e, SpvOpSelect, e->t_vec4, lt, e->c_vec4_1, e->c_vec4_0);
    }
    case 12u: {
        uint32_t ge = op2(e, SpvOpFOrdGreaterThanEqual, e->t_bvec4, a, b);
        return op3(e, SpvOpSelect, e->t_vec4, ge, e->c_vec4_1, e->c_vec4_0);
    }
    case 13u: {
        uint32_t ax = extract_f(e, a, 0);
        uint32_t fl = ext1(e, GLSL_Floor, e->t_f32, op2(e, SpvOpFAdd, e->t_f32, ax, e->c_f_001));
        store_v(e, e->v_a0, op1(e, SpvOpConvertFToS, e->t_i32, fl));
        return a;
    }
    default: return a;
    }
}

static uint32_t emit_ilu(EmitCtx *e, uint32_t op, uint32_t c)
{
    uint32_t x = extract_f(e, c, 0);
    switch (op) {
    case 1u: return c;
    case 2u: {
        uint32_t eq0 = op2(e, SpvOpFOrdEqual, e->t_bool, x, e->c_f0);
        uint32_t r = op2(e, SpvOpFDiv, e->t_f32, e->c_f1, x);
        return splat4(e, op3(e, SpvOpSelect, e->t_f32, eq0, e->c_f_pinf, r));
    }
    case 3u: {
        uint32_t r = op2(e, SpvOpFDiv, e->t_f32, e->c_f1, x);
        uint32_t ar = ext1(e, GLSL_FAbs, e->t_f32, r);
        uint32_t neg = op2(e, SpvOpFOrdLessThan, e->t_bool, r, e->c_f0);
        uint32_t s_tiny = op3(e, SpvOpSelect, e->t_f32, neg, op1(e, SpvOpFNegate, e->t_f32, e->c_f_tiny), e->c_f_tiny);
        uint32_t s_huge = op3(e, SpvOpSelect, e->t_f32, neg, op1(e, SpvOpFNegate, e->t_f32, e->c_f_huge), e->c_f_huge);
        r = op3(e, SpvOpSelect, e->t_f32, op2(e, SpvOpFOrdLessThan, e->t_bool, ar, e->c_f_tiny), s_tiny, r);
        r = op3(e, SpvOpSelect, e->t_f32, op2(e, SpvOpFOrdGreaterThan, e->t_bool, ar, e->c_f_huge), s_huge, r);
        return splat4(e, r);
    }
    case 4u: return splat4(e, ext1(e, GLSL_InverseSqrt, e->t_f32, ext1(e, GLSL_FAbs, e->t_f32, x)));
    case 5u: {
        uint32_t fl = ext1(e, GLSL_Floor, e->t_f32, x);
        return vec4_of(e, ext1(e, GLSL_Exp2, e->t_f32, fl),
                       op2(e, SpvOpFSub, e->t_f32, x, fl),
                       ext1(e, GLSL_Exp2, e->t_f32, x), e->c_f1);
    }
    case 6u: {
        uint32_t ax = ext1(e, GLSL_FAbs, e->t_f32, x);
        uint32_t eq0 = op2(e, SpvOpFOrdEqual, e->t_bool, ax, e->c_f0);
        uint32_t safe_ax = op3(e, SpvOpSelect, e->t_f32, eq0, e->c_f1, ax);
        uint32_t ev = ext1(e, GLSL_Floor, e->t_f32, ext1(e, GLSL_Log2, e->t_f32, safe_ax));
        uint32_t m = op2(e, SpvOpFDiv, e->t_f32, safe_ax, ext1(e, GLSL_Exp2, e->t_f32, ev));
        uint32_t lv = ext1(e, GLSL_Log2, e->t_f32, safe_ax);
        uint32_t normal = vec4_of(e, ev, m, lv, e->c_f1);
        uint32_t zero_v = vec4_of(e, e->c_f_ninf, e->c_f1, e->c_f_ninf, e->c_f1);
        uint32_t bv = new_id(&e->b);
        emit_op(&e->b, SpvOpCompositeConstruct, 7);
        emit(&e->b, e->t_bvec4); emit(&e->b, bv);
        emit(&e->b, eq0); emit(&e->b, eq0); emit(&e->b, eq0); emit(&e->b, eq0);
        return op3(e, SpvOpSelect, e->t_vec4, bv, zero_v, normal);
    }
    case 7u: {
        uint32_t y = extract_f(e, c, 1), w = extract_f(e, c, 3);
        uint32_t nl = ext2(e, GLSL_FMax, e->t_f32, x, e->c_f0);
        uint32_t nh = ext2(e, GLSL_FMax, e->t_f32, y, e->c_f0);
        uint32_t p = ext3(e, GLSL_FClamp, e->t_f32, w, e->c_f_127, e->c_f_p127);
        uint32_t pw = ext2(e, GLSL_Pow, e->t_f32, nh, p);
        uint32_t gt0 = op2(e, SpvOpFOrdGreaterThan, e->t_bool, x, e->c_f0);
        return vec4_of(e, e->c_f1, nl, op3(e, SpvOpSelect, e->t_f32, gt0, pw, e->c_f0), e->c_f1);
    }
    default: return c;
    }
}

uint32_t *vsh_spv_compile(const uint32_t *prog, uint32_t nins, size_t *out_words)
{
    EmitCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.b.next_id = 1;
    EmitCtx *e = &ctx;

    /* Reserve 5-word SPIR-V header */
    for (int i = 0; i < 5; i++) emit(&e->b, 0);

    emit_op(&e->b, SpvOpCapability, 2); emit(&e->b, 1); /* Shader */
    e->glsl_ext = new_id(&e->b);
    emit_op(&e->b, SpvOpExtInstImport, 6); emit(&e->b, e->glsl_ext); emit_str(&e->b, "GLSL.std.450");
    emit_op(&e->b, SpvOpMemoryModel, 3); emit(&e->b, 0); emit(&e->b, 1); /* Logical GLSL450 */

    /* Allocate IDs for entry-point interface variables before OpEntryPoint */
    uint32_t main_id = new_id(&e->b);
    e->v_gl_Position = new_id(&e->b);
    e->v_gl_PointSize = new_id(&e->b);
    e->v_gl_VertexIndex = new_id(&e->b);
    e->v_d0 = new_id(&e->b);
    e->v_d1 = new_id(&e->b);
    e->v_fog = new_id(&e->b);
    for (int i = 0; i < 4; i++) e->v_tex[i] = new_id(&e->b);
    e->v_gx = new_id(&e->b);
    e->t_rtarr_vec4 = new_id(&e->b);
    e->t_ssbo = new_id(&e->b);
    e->t_pc = new_id(&e->b);
    e->v_ssbo = new_id(&e->b);
    e->v_pc = new_id(&e->b);

    emit_op(&e->b, SpvOpEntryPoint, 16);
    emit(&e->b, 0); /* Vertex */
    emit(&e->b, main_id);
    emit_str(&e->b, "main"); /* 2 words */
    emit(&e->b, e->v_gl_Position);
    emit(&e->b, e->v_gl_PointSize);
    emit(&e->b, e->v_d0);
    emit(&e->b, e->v_d1);
    emit(&e->b, e->v_fog);
    emit(&e->b, e->v_tex[0]);
    emit(&e->b, e->v_tex[1]);
    emit(&e->b, e->v_tex[2]);
    emit(&e->b, e->v_tex[3]);
    emit(&e->b, e->v_gx);
    emit(&e->b, e->v_gl_VertexIndex);

    /* Decorations (must precede types/constants/globals) */
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_gl_Position); emit(&e->b, Dec_BuiltIn); emit(&e->b, BI_Position);
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_gl_PointSize); emit(&e->b, Dec_BuiltIn); emit(&e->b, BI_PointSize);
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_gl_VertexIndex); emit(&e->b, Dec_BuiltIn); emit(&e->b, BI_VertexIndex);
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_d0);  emit(&e->b, Dec_Location); emit(&e->b, 0);
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_d1);  emit(&e->b, Dec_Location); emit(&e->b, 1);
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_fog); emit(&e->b, Dec_Location); emit(&e->b, 2);
    for (uint32_t i = 0; i < 4; i++) {
        emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_tex[i]); emit(&e->b, Dec_Location); emit(&e->b, 3 + i);
    }
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_gx); emit(&e->b, Dec_Location); emit(&e->b, 7);

    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->t_rtarr_vec4); emit(&e->b, Dec_ArrayStride); emit(&e->b, 16);
    emit_op(&e->b, SpvOpDecorate, 3); emit(&e->b, e->t_ssbo); emit(&e->b, Dec_BufferBlock);
    emit_op(&e->b, SpvOpMemberDecorate, 5); emit(&e->b, e->t_ssbo); emit(&e->b, 0); emit(&e->b, Dec_Offset); emit(&e->b, 0);
    emit_op(&e->b, SpvOpMemberDecorate, 4); emit(&e->b, e->t_ssbo); emit(&e->b, 0); emit(&e->b, Dec_NonWritable);
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_ssbo); emit(&e->b, Dec_DescriptorSet); emit(&e->b, 0);
    emit_op(&e->b, SpvOpDecorate, 4); emit(&e->b, e->v_ssbo); emit(&e->b, Dec_Binding); emit(&e->b, 5);

    emit_op(&e->b, SpvOpDecorate, 3); emit(&e->b, e->t_pc); emit(&e->b, Dec_Block);
    static const uint32_t pc_off[14] = {0, 8, 12, 16, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60};
    for (uint32_t i = 0; i < 14; i++) {
        emit_op(&e->b, SpvOpMemberDecorate, 5); emit(&e->b, e->t_pc); emit(&e->b, i); emit(&e->b, Dec_Offset); emit(&e->b, pc_off[i]);
    }

    /* Types */
    e->t_void = new_id(&e->b); emit_op(&e->b, SpvOpTypeVoid, 2); emit(&e->b, e->t_void);
    e->t_bool = new_id(&e->b); emit_op(&e->b, SpvOpTypeBool, 2); emit(&e->b, e->t_bool);
    e->t_u32  = new_id(&e->b); emit_op(&e->b, SpvOpTypeInt, 4); emit(&e->b, e->t_u32); emit(&e->b, 32); emit(&e->b, 0);
    e->t_i32  = new_id(&e->b); emit_op(&e->b, SpvOpTypeInt, 4); emit(&e->b, e->t_i32); emit(&e->b, 32); emit(&e->b, 1);
    e->t_f32  = new_id(&e->b); emit_op(&e->b, SpvOpTypeFloat, 3); emit(&e->b, e->t_f32); emit(&e->b, 32);
    e->t_vec2 = new_id(&e->b); emit_op(&e->b, SpvOpTypeVector, 4); emit(&e->b, e->t_vec2); emit(&e->b, e->t_f32); emit(&e->b, 2);
    e->t_vec4 = new_id(&e->b); emit_op(&e->b, SpvOpTypeVector, 4); emit(&e->b, e->t_vec4); emit(&e->b, e->t_f32); emit(&e->b, 4);
    e->t_bvec4 = new_id(&e->b); emit_op(&e->b, SpvOpTypeVector, 4); emit(&e->b, e->t_bvec4); emit(&e->b, e->t_bool); emit(&e->b, 4);

    emit_op(&e->b, SpvOpTypeRuntimeArray, 3); emit(&e->b, e->t_rtarr_vec4); emit(&e->b, e->t_vec4);
    emit_op(&e->b, SpvOpTypeStruct, 3); emit(&e->b, e->t_ssbo); emit(&e->b, e->t_rtarr_vec4);

    /* PC struct: 14 fields matching xbox_vsh.vert exactly (64 bytes) */
    emit_op(&e->b, SpvOpTypeStruct, 16);
    emit(&e->b, e->t_pc);
    emit(&e->b, e->t_vec2); /* 0: inv_size (0) */
    emit(&e->b, e->t_f32);  /* 1: inv_zmax (8) */
    emit(&e->b, e->t_f32);  /* 2: fog_mode (12) */
    emit(&e->b, e->t_vec2); /* 3: fog_param (16) */
    emit(&e->b, e->t_f32);  /* 4: point_size (24) */
    emit(&e->b, e->t_f32);  /* 5: point_params (28) */
    emit(&e->b, e->t_u32);  /* 6: in_base (32) */
    emit(&e->b, e->t_u32);  /* 7: nin (36) */
    emit(&e->b, e->t_u32);  /* 8: prog_base (40) */
    emit(&e->b, e->t_u32);  /* 9: const_base (44) */
    emit(&e->b, e->t_f32);  /* 10: squeeze2d (48) */
    emit(&e->b, e->t_f32);  /* 11: squeeze_all (52) */
    emit(&e->b, e->t_f32);  /* 12: hud_shift (56) */
    emit(&e->b, e->t_f32);  /* 13: keep_edges (60) */

    /* Pointer types */
    e->ptr_in_i32    = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_in_i32);    emit(&e->b, SC_Input); emit(&e->b, e->t_i32);
    e->ptr_out_vec4  = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_out_vec4);  emit(&e->b, SC_Output); emit(&e->b, e->t_vec4);
    e->ptr_out_f32   = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_out_f32);   emit(&e->b, SC_Output); emit(&e->b, e->t_f32);
    e->ptr_fn_vec4   = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_fn_vec4);   emit(&e->b, SC_Function); emit(&e->b, e->t_vec4);
    e->ptr_fn_i32    = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_fn_i32);    emit(&e->b, SC_Function); emit(&e->b, e->t_i32);
    e->ptr_ssbo      = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_ssbo);      emit(&e->b, SC_Uniform); emit(&e->b, e->t_ssbo);
    e->ptr_ssbo_vec4 = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_ssbo_vec4); emit(&e->b, SC_Uniform); emit(&e->b, e->t_vec4);
    e->ptr_pc        = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_pc);        emit(&e->b, SC_PushConstant); emit(&e->b, e->t_pc);
    e->ptr_pc_vec2   = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_pc_vec2);   emit(&e->b, SC_PushConstant); emit(&e->b, e->t_vec2);
    e->ptr_pc_f32    = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_pc_f32);    emit(&e->b, SC_PushConstant); emit(&e->b, e->t_f32);
    e->ptr_pc_u32    = new_id(&e->b); emit_op(&e->b, SpvOpTypePointer, 4); emit(&e->b, e->ptr_pc_u32);    emit(&e->b, SC_PushConstant); emit(&e->b, e->t_u32);

    uint32_t t_fn = new_id(&e->b);
    emit_op(&e->b, SpvOpTypeFunction, 3); emit(&e->b, t_fn); emit(&e->b, e->t_void);

    /* Constants */
    #define MK_F(fld, val) do { e->fld = new_id(&e->b); emit_op(&e->b, SpvOpConstant, 4); emit(&e->b, e->t_f32); emit(&e->b, e->fld); emit(&e->b, f32_bits(val)); } while (0)
    #define MK_FU(fld, bits) do { e->fld = new_id(&e->b); emit_op(&e->b, SpvOpConstant, 4); emit(&e->b, e->t_f32); emit(&e->b, e->fld); emit(&e->b, (bits)); } while (0)
    MK_F(c_f0, 0.0f); MK_F(c_f1, 1.0f); MK_F(c_f2, 2.0f); MK_F(c_f05, 0.5f); MK_F(c_fm1, -1.0f);
    MK_F(c_f64, 64.0f); MK_F(c_f_127, -127.9961f); MK_F(c_f_p127, 127.9961f);
    MK_F(c_f_tiny, 5.42101e-20f); MK_F(c_f_huge, 1.884467e19f);
    MK_FU(c_f_ninf, 0xFF800000u); MK_FU(c_f_pinf, 0x7F800000u);
    MK_F(c_f_001, 0.001f); MK_F(c_f_999, 0.999f);
    MK_F(c_f_15, 1.5f); MK_F(c_f_16, 16.0f); MK_F(c_f_32, 32.0f);
    MK_F(c_f_800, 2048.0f); MK_F(c_f_801, 2049.0f); MK_F(c_f_802, 2050.0f); MK_F(c_f_803, 2051.0f); MK_F(c_f_804, 2052.0f);

    uint32_t u_c[16];
    for (uint32_t i = 0; i < 16; i++) {
        u_c[i] = new_id(&e->b);
        emit_op(&e->b, SpvOpConstant, 4); emit(&e->b, e->t_u32); emit(&e->b, u_c[i]); emit(&e->b, i);
    }
    e->c_u0 = u_c[0]; e->c_u1 = u_c[1]; e->c_u2 = u_c[2]; e->c_u3 = u_c[3];
    e->c_u4 = u_c[4]; e->c_u5 = u_c[5]; e->c_u6 = u_c[6]; e->c_u7 = u_c[7];
    e->c_u8 = u_c[8]; e->c_u9 = u_c[9]; e->c_u10 = u_c[10]; e->c_u11 = u_c[11];
    e->c_u12 = u_c[12]; e->c_u13 = u_c[13]; e->c_u14 = u_c[14]; e->c_u15 = u_c[15];

    e->c_i0 = new_id(&e->b); emit_op(&e->b, SpvOpConstant, 4); emit(&e->b, e->t_i32); emit(&e->b, e->c_i0); emit(&e->b, 0);
    e->c_i192 = new_id(&e->b); emit_op(&e->b, SpvOpConstant, 4); emit(&e->b, e->t_i32); emit(&e->b, e->c_i192); emit(&e->b, 192);

    e->c_vec4_0 = new_id(&e->b);
    emit_op(&e->b, SpvOpConstantComposite, 7); emit(&e->b, e->t_vec4); emit(&e->b, e->c_vec4_0);
    emit(&e->b, e->c_f0); emit(&e->b, e->c_f0); emit(&e->b, e->c_f0); emit(&e->b, e->c_f0);

    e->c_vec4_1 = new_id(&e->b);
    emit_op(&e->b, SpvOpConstantComposite, 7); emit(&e->b, e->t_vec4); emit(&e->b, e->c_vec4_1);
    emit(&e->b, e->c_f1); emit(&e->b, e->c_f1); emit(&e->b, e->c_f1); emit(&e->b, e->c_f1);

    e->c_vec4_w1 = new_id(&e->b);
    emit_op(&e->b, SpvOpConstantComposite, 7); emit(&e->b, e->t_vec4); emit(&e->b, e->c_vec4_w1);
    emit(&e->b, e->c_f0); emit(&e->b, e->c_f0); emit(&e->b, e->c_f0); emit(&e->b, e->c_f1);

    /* Pre-scan prog for constant indices used by src() */
    uint32_t c_u_arr[192] = {0}, c_i_arr[256] = {0};
    for (uint32_t s = 0; s < nins; s++) {
        const uint32_t *ins = prog + s * 8;
        uint32_t ws[3] = {ins[2], ins[3], ins[4]};
        for (int k = 0; k < 3; k++) {
            uint32_t w = ws[k];
            if ((w & 3u) != 1u && (w & 3u) != 2u) {
                if ((w >> 11) & 1u) {
                    uint32_t cidx = (w >> 20) & 255u;
                    if (!c_i_arr[cidx]) {
                        c_i_arr[cidx] = new_id(&e->b);
                        emit_op(&e->b, SpvOpConstant, 4); emit(&e->b, e->t_i32); emit(&e->b, c_i_arr[cidx]); emit(&e->b, cidx);
                    }
                } else {
                    uint32_t cidx = (w >> 20) & 255u;
                    if (cidx >= 192u) cidx = 0u;
                    if (cidx >= 16u && !c_u_arr[cidx]) {
                        c_u_arr[cidx] = new_id(&e->b);
                        emit_op(&e->b, SpvOpConstant, 4); emit(&e->b, e->t_u32); emit(&e->b, c_u_arr[cidx]); emit(&e->b, cidx);
                    }
                }
            }
        }
        if ((ins[0] >> 26) & 1u) break;
    }
    for (uint32_t i = 0; i < 16; i++) c_u_arr[i] = u_c[i];

    /* Global variables */
    #define MK_VAR(vid, pt, sc) do { emit_op(&e->b, SpvOpVariable, 4); emit(&e->b, (pt)); emit(&e->b, (vid)); emit(&e->b, (sc)); } while (0)
    MK_VAR(e->v_gl_Position, e->ptr_out_vec4, SC_Output);
    MK_VAR(e->v_gl_PointSize, e->ptr_out_f32, SC_Output);
    MK_VAR(e->v_gl_VertexIndex, e->ptr_in_i32, SC_Input);
    MK_VAR(e->v_d0, e->ptr_out_vec4, SC_Output);
    MK_VAR(e->v_d1, e->ptr_out_vec4, SC_Output);
    MK_VAR(e->v_fog, e->ptr_out_vec4, SC_Output);
    for (int i = 0; i < 4; i++) MK_VAR(e->v_tex[i], e->ptr_out_vec4, SC_Output);
    MK_VAR(e->v_gx, e->ptr_out_f32, SC_Output);
    MK_VAR(e->v_ssbo, e->ptr_ssbo, SC_Uniform);
    MK_VAR(e->v_pc, e->ptr_pc, SC_PushConstant);

    /* main() */
    emit_op(&e->b, SpvOpFunction, 5);
    emit(&e->b, e->t_void); emit(&e->b, main_id); emit(&e->b, 0); emit(&e->b, t_fn);
    uint32_t lbl = new_id(&e->b);
    emit_op(&e->b, SpvOpLabel, 2); emit(&e->b, lbl);

    for (int i = 0; i < 13; i++) {
        e->v_R[i] = new_id(&e->b); MK_VAR(e->v_R[i], e->ptr_fn_vec4, SC_Function);
        e->v_O[i] = new_id(&e->b); MK_VAR(e->v_O[i], e->ptr_fn_vec4, SC_Function);
    }
    e->v_a0 = new_id(&e->b); MK_VAR(e->v_a0, e->ptr_fn_i32, SC_Function);

    for (int i = 0; i < 13; i++) {
        store_v(e, e->v_R[i], e->c_vec4_0);
        store_v(e, e->v_O[i], (i == 3 || i == 4 || i >= 9) ? e->c_vec4_w1 : e->c_vec4_0);
    }
    store_v(e, e->v_a0, e->c_i0);

    uint32_t in_base = pc_u32(e, u_c[6]);
    uint32_t nin = pc_u32(e, u_c[7]);
    uint32_t vidx = op1(e, SpvOpBitcast, e->t_u32, load_v(e, e->t_i32, e->v_gl_VertexIndex));
    e->id_vbase = op2(e, SpvOpIAdd, e->t_u32, in_base, op2(e, SpvOpIMul, e->t_u32, vidx, nin));
    e->id_const_base = pc_u32(e, u_c[9]);

    /* Unroll the NV2A vertex program instructions */
    for (uint32_t s = 0; s < nins; s++) {
        const uint32_t *ins = prog + s * 8;
        uint32_t ctl = ins[0];
        uint32_t oaddr = ins[1];
        uint32_t srcA = ins[2], srcB = ins[3], srcC = ins[4];
        uint32_t mop = ctl & 15u, iop = (ctl >> 4) & 7u;
        uint32_t mmask = (ctl >> 8) & 15u, imask = (ctl >> 12) & 15u;
        uint32_t tdst = (ctl >> 16) & 15u, omask = (ctl >> 20) & 15u;

        uint32_t mr = e->c_vec4_0, ir = e->c_vec4_0;
        if (mop != 0u) {
            uint32_t a = emit_src(e, srcA, u_c, c_u_arr, c_i_arr);
            uint32_t b = (mop == 1u || mop == 3u || mop == 13u) ? e->c_vec4_0 : emit_src(e, srcB, u_c, c_u_arr, c_i_arr);
            uint32_t c = (mop == 3u || mop == 4u) ? emit_src(e, srcC, u_c, c_u_arr, c_i_arr) : e->c_vec4_0;
            mr = emit_mac(e, mop, a, b, c);
        }
        if (iop != 0u) {
            uint32_t c = emit_src(e, srcC, u_c, c_u_arr, c_i_arr);
            ir = emit_ilu(e, iop, c);
        }
        if (mop != 0u && mop != 13u && mmask != 0u && tdst <= 12u)
            emit_masked_store(e, e->v_R[tdst], mr, mmask);
        if (iop != 0u && imask != 0u) {
            uint32_t it = mop != 0u ? 1u : tdst;
            if (it <= 12u)
                emit_masked_store(e, e->v_R[it], ir, imask);
        }
        if (omask != 0u && ((ctl >> 25) & 1u)) {
            uint32_t v = ((ctl >> 24) & 1u) ? ir : mr;
            if (oaddr == 0u)
                emit_masked_store(e, e->v_R[12], v, omask);
            else if (oaddr < 13u)
                emit_masked_store(e, e->v_O[oaddr], v, omask);
        }
        if ((ctl >> 26) & 1u)
            break;
    }

    /* Post-program tail matching xbox_vsh.vert */
    uint32_t pos = load_v(e, e->t_vec4, e->v_R[12]);
    uint32_t px = extract_f(e, pos, 0), py = extract_f(e, pos, 1);
    uint32_t pz = extract_f(e, pos, 2), w = extract_f(e, pos, 3);

    uint32_t inv_size = load_v(e, e->t_vec2, ac1(e, e->ptr_pc_vec2, e->v_pc, e->c_u0));
    uint32_t inv_x = extract_f(e, inv_size, 0), inv_y = extract_f(e, inv_size, 1);
    uint32_t gx = op2(e, SpvOpFMul, e->t_f32, px, inv_x);
    uint32_t gy = op2(e, SpvOpFMul, e->t_f32, py, inv_y);
    uint32_t ndc_x = op2(e, SpvOpFSub, e->t_f32, op2(e, SpvOpFMul, e->t_f32, gx, e->c_f2), e->c_f1);
    uint32_t ndc_y = op2(e, SpvOpFSub, e->t_f32, op2(e, SpvOpFMul, e->t_f32, gy, e->c_f2), e->c_f1);

    uint32_t sq2d = pc_f32(e, u_c[10]);
    uint32_t sqall = pc_f32(e, u_c[11]);
    uint32_t hshift = pc_f32(e, u_c[12]);
    uint32_t kedg = pc_f32(e, u_c[13]);

    uint32_t is_sqall = op2(e, SpvOpFOrdGreaterThan, e->t_bool, sqall, e->c_f05);
    uint32_t w_eq1 = op2(e, SpvOpFOrdEqual, e->t_bool, w, e->c_f1);
    uint32_t kedg_lt = op2(e, SpvOpFOrdLessThan, e->t_bool, kedg, e->c_f05);
    uint32_t abs_ndc = ext1(e, GLSL_FAbs, e->t_f32, ndc_x);
    uint32_t ndc_lt = op2(e, SpvOpFOrdLessThan, e->t_bool, abs_ndc, e->c_f_999);
    uint32_t do_2d = op2(e, SpvOpLogicalAnd, e->t_bool, w_eq1, op2(e, SpvOpLogicalOr, e->t_bool, kedg_lt, ndc_lt));

    uint32_t x_sqall = op2(e, SpvOpFMul, e->t_f32, ndc_x, sq2d);
    uint32_t x_2d = op2(e, SpvOpFAdd, e->t_f32, x_sqall, hshift);
    ndc_x = op3(e, SpvOpSelect, e->t_f32, is_sqall, x_sqall, op3(e, SpvOpSelect, e->t_f32, do_2d, x_2d, ndc_x));

    uint32_t w_eq0 = op2(e, SpvOpFOrdEqual, e->t_bool, w, e->c_f0);
    uint32_t safe_w = op3(e, SpvOpSelect, e->t_f32, w_eq0, e->c_f1, w);
    uint32_t rw = op3(e, SpvOpSelect, e->t_f32, w_eq0, e->c_f_huge, op2(e, SpvOpFDiv, e->t_f32, e->c_f1, safe_w));
    uint32_t abs_rw = ext1(e, GLSL_FAbs, e->t_f32, rw);
    uint32_t rw_neg = op2(e, SpvOpFOrdLessThan, e->t_bool, rw, e->c_f0);
    uint32_t clamp_rw = op3(e, SpvOpSelect, e->t_f32, rw_neg, op1(e, SpvOpFNegate, e->t_f32, e->c_f_huge), e->c_f_huge);
    rw = op3(e, SpvOpSelect, e->t_f32, op2(e, SpvOpFOrdGreaterThan, e->t_bool, abs_rw, e->c_f_huge), clamp_rw, rw);

    uint32_t inv_zmax = pc_f32(e, u_c[1]);
    uint32_t out_x = op2(e, SpvOpFDiv, e->t_f32, ndc_x, rw);
    uint32_t out_y = op2(e, SpvOpFDiv, e->t_f32, ndc_y, rw);
    uint32_t out_z = op2(e, SpvOpFDiv, e->t_f32, op2(e, SpvOpFMul, e->t_f32, pz, inv_zmax), rw);
    store_v(e, e->v_gl_Position, vec4_of(e, out_x, out_y, out_z, w));

    uint32_t o3 = load_v(e, e->t_vec4, e->v_O[3]);
    uint32_t o4 = load_v(e, e->t_vec4, e->v_O[4]);
    store_v(e, e->v_d0, ext3(e, GLSL_FClamp, e->t_vec4, o3, e->c_vec4_0, e->c_vec4_1));
    store_v(e, e->v_d1, ext3(e, GLSL_FClamp, e->t_vec4, o4, e->c_vec4_0, e->c_vec4_1));

    /* fog_factor(O[5].x) */
    uint32_t fog_mode = pc_f32(e, u_c[2]);
    uint32_t fog_off = op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f0);
    uint32_t fog_p = load_v(e, e->t_vec2, ac1(e, e->ptr_pc_vec2, e->v_pc, e->c_u3));
    uint32_t fpx = extract_f(e, fog_p, 0), fpy = extract_f(e, fog_p, 1);
    uint32_t fd = extract_f(e, load_v(e, e->t_vec4, e->v_O[5]), 0);
    uint32_t m_exp = op2(e, SpvOpLogicalOr, e->t_bool,
                         op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f_800),
                         op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f_802));
    uint32_t m_exp2 = op2(e, SpvOpLogicalOr, e->t_bool,
                          op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f_801),
                          op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f_803));
    uint32_t m_abs = op2(e, SpvOpLogicalOr, e->t_bool,
                         op2(e, SpvOpLogicalOr, e->t_bool,
                             op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f_802),
                             op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f_803)),
                         op2(e, SpvOpFOrdEqual, e->t_bool, fog_mode, e->c_f_804));
    uint32_t f_lin = op2(e, SpvOpFSub, e->t_f32, op2(e, SpvOpFAdd, e->t_f32, fpx, op2(e, SpvOpFMul, e->t_f32, fd, fpy)), e->c_f1);
    uint32_t d_py = op2(e, SpvOpFMul, e->t_f32, fd, fpy);
    uint32_t f_e1 = op2(e, SpvOpFSub, e->t_f32, op2(e, SpvOpFAdd, e->t_f32, fpx, ext1(e, GLSL_Exp2, e->t_f32, op2(e, SpvOpFMul, e->t_f32, d_py, e->c_f_16))), e->c_f_15);
    uint32_t f_e2 = op2(e, SpvOpFSub, e->t_f32, op2(e, SpvOpFAdd, e->t_f32, fpx, ext1(e, GLSL_Exp2, e->t_f32, op1(e, SpvOpFNegate, e->t_f32, op2(e, SpvOpFMul, e->t_f32, op2(e, SpvOpFMul, e->t_f32, d_py, d_py), e->c_f_32)))), e->c_f_15);
    uint32_t fo = op3(e, SpvOpSelect, e->t_f32, m_exp, f_e1, op3(e, SpvOpSelect, e->t_f32, m_exp2, f_e2, f_lin));
    fo = op3(e, SpvOpSelect, e->t_f32, m_abs, ext1(e, GLSL_FAbs, e->t_f32, fo), fo);
    fo = op3(e, SpvOpSelect, e->t_f32, op1(e, SpvOpIsNan, e->t_bool, fo), e->c_f1, fo);
    fo = ext3(e, GLSL_FClamp, e->t_f32, fo, e->c_f0, e->c_f1);
    fo = op3(e, SpvOpSelect, e->t_f32, fog_off, e->c_f1, fo);
    store_v(e, e->v_fog, vec4_of(e, fo, e->c_f0, e->c_f0, e->c_f0));

    for (int i = 0; i < 4; i++)
        store_v(e, e->v_tex[i], load_v(e, e->t_vec4, e->v_O[9 + i]));
    store_v(e, e->v_gx, gx);

    uint32_t psize = pc_f32(e, u_c[4]);
    uint32_t pparams = pc_f32(e, u_c[5]);
    uint32_t o6x = extract_f(e, load_v(e, e->t_vec4, e->v_O[6]), 0);
    uint32_t p_dyn = op2(e, SpvOpFMul, e->t_f32, ext3(e, GLSL_FClamp, e->t_f32, o6x, e->c_f1, e->c_f64), pparams);
    uint32_t p_on = op2(e, SpvOpFOrdGreaterThan, e->t_bool, pparams, e->c_f0);
    store_v(e, e->v_gl_PointSize, op3(e, SpvOpSelect, e->t_f32, p_on, p_dyn, psize));

    emit_op(&e->b, SpvOpReturn, 1);
    emit_op(&e->b, SpvOpFunctionEnd, 1);

    /* Patch SPIR-V 1.0 header */
    e->b.w[0] = 0x07230203u;
    e->b.w[1] = 0x00010000u;
    e->b.w[2] = 0u;
    e->b.w[3] = e->b.next_id;
    e->b.w[4] = 0u;

    *out_words = e->b.len;
    return e->b.w;
}
