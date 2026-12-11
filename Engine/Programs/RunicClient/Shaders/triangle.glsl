// RunicClient's triangle (slice 2), baked at build time by runic_renderer_bake_shader (REN-2): the
// corners from a vertex buffer of vec2, the tint from a uniform buffer at set 0, binding 0.

#[vertex]

#version 450

#VERSION_DEFINES

layout(location = 0) in vec2 inPosition;

void main() {
    gl_Position = vec4(inPosition, 0.0, 1.0);
}

#[fragment]

#version 450

#VERSION_DEFINES

layout(set = 0, binding = 0) uniform Tint {
    vec4 color;
} tint;

layout(location = 0) out vec4 outColor;

void main() {
    outColor = tint.color;
}
