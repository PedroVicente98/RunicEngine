// REN-3's device tests: an indexed quad with positions and uvs in two vertex buffers, a texture and a
// sampler bound apart, a depth from a push constant, and a specialization constant that flips the
// color channels.

#[vertex]

#version 450

#VERSION_DEFINES

layout(location = 0) in vec2 in_position;
layout(location = 1) in vec2 in_uv;
layout(location = 0) out vec2 uv;

layout(push_constant, std430) uniform Params {
    float depth;
} params;

void main() {
    uv = in_uv;
    gl_Position = vec4(in_position, params.depth, 1.0);
}

#[fragment]

#version 450

#VERSION_DEFINES

layout(constant_id = 0) const bool kSwapRedAndBlue = false;

layout(set = 0, binding = 0) uniform texture2D color_texture;
layout(set = 0, binding = 1) uniform sampler color_sampler;
layout(set = 0, binding = 2) uniform texture2D layers[2];

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 frag_color;

void main() {
    vec4 color = texture(sampler2D(color_texture, color_sampler), uv);
    color.rgb += texture(sampler2D(layers[1], color_sampler), uv).rgb;
    frag_color = kSwapRedAndBlue ? color.bgra : color;
}
