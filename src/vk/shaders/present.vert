#version 450

/* Fullscreen triangle for the swapchain present blit. vkr sets the viewport to
 * the picture's destination rectangle inside the swapchain image; uv = q maps
 * the source image 0..1 across exactly that rectangle. */
layout(location = 0) out vec2 v_uv;

void main()
{
    vec2 q = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(q * 2.0 - 1.0, 0.0, 1.0);
    v_uv = q;
}
