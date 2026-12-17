# Runic::Importer › Source/Gltf

glTF and GLB through fastgltf: the default scene's nodes with their transforms, Godot's naming suffixes, welding and vertex order through meshoptimizer.

- **Filled by:** IMP-1 (slice 12)
- **Status:** IMP-1 (slice 12) wrote `GltfImport.hpp`/`.cpp`.

Private to `Runic::Importer`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Importer` (or `Runic::Importer::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
