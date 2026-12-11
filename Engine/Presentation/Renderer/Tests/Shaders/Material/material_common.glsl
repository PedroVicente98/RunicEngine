// What every stage of the test template shares: the material's uniform block at set 0.

#ifdef MATERIAL_UNIFORMS_USED
layout(set = 0, binding = 0, std140) uniform MaterialUniforms {
#MATERIAL_UNIFORMS
} material;
#endif
