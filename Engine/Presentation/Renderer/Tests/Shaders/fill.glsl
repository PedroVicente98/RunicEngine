// REN-3's device tests: writes a specialization constant into every element of a storage buffer.

#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 1) in;
layout(constant_id = 0) const uint kValue = 1u;

layout(set = 0, binding = 0, std430) restrict writeonly buffer Values {
    uint values[];
} values;

void main() {
    values.values[gl_GlobalInvocationID.x] = kValue;
}
