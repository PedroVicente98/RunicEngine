// REN-1's test triangle, baked at build time (REN-2): one vertex buffer of vec2, the color in a
// uniform buffer at set 0.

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
#ifdef HALF_BRIGHT
    outColor = vec4(tint.color.rgb * 0.5, tint.color.a);
#else
    outColor = tint.color;
#endif
}
