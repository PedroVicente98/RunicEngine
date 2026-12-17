# Runic::Importer › Source/Images

Godot's Image code, the part an import needs, its calls into the GPU-format compressors, and its PNG and JPEG loaders.

- **Filled by:** IMP-1 (slice 12)
- **Status:** IMP-1 (slice 12) wrote `Image.cpp` (Godot's core/io/image.cpp: the format table, levels, conversion, mipmaps, detection, the import fixes), `ImageCompress.cpp` (Godot's etcpak, cvtt and astcenc modules: the compressors' calls) and `ImageLoaders.cpp` (Godot's PNG driver and libjpeg-turbo loader). Every file carries Godot's MIT header and its line of origin.

Private to `Runic::Importer`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Importer` (or `Runic::Importer::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
