# Runic::Importer › Source/Gltf

glTF and GLB through fastgltf: the default scene's nodes with their transforms, Godot's naming suffixes, collision welded and in vertex order through meshoptimizer; Godot 4.8's ImporterMesh steps on the visual surfaces (LODs, shadow meshes, cache and fetch order).

- **Filled by:** IMP-1 (slice 12), IMP-4 (slice 14b)
- **Status:** IMP-1 (slice 12) wrote `GltfImport.hpp`/`.cpp`; IMP-4 (slice 14b) wrote `ImporterMesh.cpp` (Godot's `importer_mesh.cpp`) and routed the visual surfaces through it.

Private to `Runic::Importer`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Importer` (or `Runic::Importer::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
