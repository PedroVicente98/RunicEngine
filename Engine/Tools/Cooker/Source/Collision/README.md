# Runic::Cooker › Source/Collision

Jolt collision cooking, meshoptimizer for collision meshes.

- **Filled by:** COOK-1 (slice 12)
- **Status:** COOK-1 (slice 12) wrote `CollisionCooking.hpp`/`.cpp`: triangles scaled per placement, welded to a 0.1 mm grid, cleaned, proven buildable by Jolt through Runic::Physics; the visual mesh merged with its normals. Slice 12 added `SimplifyCollision` (meshoptimizer) and mirrored scales (each triangle turned back to face out)

Private to `Runic::Cooker`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Cooker` (or `Runic::Cooker::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
