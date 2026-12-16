#version 450

/* 2D overlay over the presented frame (touch pad, port screens): window pixels
 * -> clip space, with a per-vertex colour and texture coordinate. */
layout(location = 0) in vec2 pos;   /* swapchain pixels, top-left origin */
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 col;   /* straight alpha */

layout(push_constant) uniform P {
    vec2 size;          /* swapchain extent in pixels */
    float textured;     /* 1: sample the overlay texture */
    float pad;
} pc;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_col;

void main()
{
    gl_Position = vec4(pos.x / pc.size.x * 2.0 - 1.0, pos.y / pc.size.y * 2.0 - 1.0, 0.0, 1.0);
    v_uv = uv;
    v_col = col;
}
