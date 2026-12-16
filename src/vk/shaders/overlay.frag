#version 450

/* Overlay fragment: texture * vertex colour, straight alpha (blended over the
 * presented frame with SRC_ALPHA / ONE_MINUS_SRC_ALPHA). Untextured geometry
 * draws white * colour, as SDL_RenderGeometry does with no texture. */
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_col;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D tex;

layout(push_constant) uniform P {
    vec2 size;
    float textured;
    float pad;
} pc;

void main()
{
    vec4 t = pc.textured > 0.5 ? texture(tex, v_uv) : vec4(1.0);
    out_color = t * v_col;
}
