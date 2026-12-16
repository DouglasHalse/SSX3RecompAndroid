#version 450

/* Swapchain present blit: the frame, with the title's gamma ramp applied from
 * a 256x1 LUT exactly as xbox_FramebufferApplyGamma does on the CPU (index =
 * round(channel * 255)). The SDL presenter path gamma-copies on the CPU; this
 * is the GPU form, so the frame never leaves the GPU except for the 640x480
 * guest copy. */
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D frame;
layout(set = 0, binding = 1) uniform sampler2D lut;

layout(push_constant) uniform P {
    float use_lut;      /* 1: apply the ramp */
    float pad0, pad1, pad2;
} pc;

void main()
{
    vec3 c = texture(frame, v_uv).rgb;
    if (pc.use_lut > 0.5) {
        ivec3 i = ivec3(clamp(c * 255.0 + 0.5, 0.0, 255.0));
        c.r = texelFetch(lut, ivec2(i.r, 0), 0).r;
        c.g = texelFetch(lut, ivec2(i.g, 0), 0).g;
        c.b = texelFetch(lut, ivec2(i.b, 0), 0).b;
    }
    out_color = vec4(c, 1.0);
}
