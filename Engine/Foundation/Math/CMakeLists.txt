# Runic::Math (Foundation, below Core): GLM's types and functions under Runic names and Runic geometry (AABB, Plane,
# Frustum, Ray, Rect, Basis). MATH-1 (slice 0) starts it. Contract: ARCHITECTURE.md.
runic_add_module(Math
    GROUP Foundation
    PUBLIC_DEPS glm
    HEADLESS)

# The type rule (RunicDocs › World space coordinates, cells and activation › Which values are 64-bit): a GLM vector
# changes precision only explicitly. Public, so every target that includes Math compiles GLM the same way.
target_compile_definitions(runic_math PUBLIC GLM_FORCE_EXPLICIT_CTOR)
