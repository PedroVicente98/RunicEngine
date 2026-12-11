// A minimal spatial template for REN-2's material tests, in Godot's ShaderRD format: a full-screen
// triangle whose fragment stage runs the material's fragment() code and writes ALBEDO and ALPHA.
// The scene renderer's real templates arrive with REN-3.

#[vertex]

#version 450

#VERSION_DEFINES

#include "material_common.glsl"

#GLOBALS

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vec3 vertex = vec3(uv * 2.0 - 1.0, 0.0);
    {
#CODE : VERTEX
    }
    gl_Position = vec4(vertex, 1.0);
}

#[fragment]

#version 450

#VERSION_DEFINES

#include "material_common.glsl"

#GLOBALS

layout(location = 0) out vec4 frag_color;

void main() {
    vec3 albedo = vec3(1.0);
    float alpha = 1.0;
    {
#CODE : FRAGMENT
    }
    frag_color = vec4(albedo, alpha);
}
