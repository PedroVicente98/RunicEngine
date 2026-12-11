// REN-1's test compute shader, baked at build time (REN-2): destination = source * factor + offset.

#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 64) in;

layout(set = 0, binding = 0, std430) readonly buffer Source {
    uint values[];
} source;

layout(set = 0, binding = 1, std430) writeonly buffer Destination {
    uint values[];
} destination;

layout(push_constant) uniform Params {
    uint factor;
    uint offset;
} params;

void main() {
    uint i = gl_GlobalInvocationID.x;
    destination.values[i] = source.values[i] * params.factor + params.offset;
}
