// The development overlay's shader (DEV-1): ImGui's vertices (position and uv in pixels and texels, an RGBA8 color)
// scaled to clip space by a push constant, the color times the texture it names. The same inputs and math as the
// shader of ImGui's Vulkan backend, written for the Renderer's bake tool, with the texture and its sampler bound
// together. The swapchain is UNORM: ImGui's colors are written as they are, already sRGB.

#[vertex]

#version 450

#VERSION_DEFINES

layout(location = 0) in vec2 in_position;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;

layout(push_constant, std430) uniform Params {
    vec2 scale;
    vec2 translate;
} params;

layout(location = 0) out vec4 color;
layout(location = 1) out vec2 uv;

void main() {
    color = in_color;
    uv = in_uv;
    gl_Position = vec4(in_position * params.scale + params.translate, 0.0, 1.0);
}

#[fragment]

#version 450

#VERSION_DEFINES

layout(set = 0, binding = 0) uniform sampler2D overlay_texture;

layout(location = 0) in vec4 color;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 frag_color;

void main() {
    frag_color = color * texture(overlay_texture, uv);
}
