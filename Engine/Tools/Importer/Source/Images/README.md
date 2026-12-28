# Runic::Importer › Source/Images

Godot's Image code, the part an import needs, its calls into the GPU-format compressors, and its PNG and JPEG loaders.

- **Filled by:** IMP-1 (slice 12), IMP-3 (slice 14a)
- **Status:** IMP-1 (slice 12) wrote `Image.cpp` (Godot's core/io/image.cpp: the format table, levels, conversion, mipmaps, detection, the import fixes), `ImageCompress.cpp` (Godot's etcpak, cvtt and astcenc modules: the compressors' calls) and `ImageLoaders.cpp` (Godot's PNG driver and libjpeg-turbo loader). IMP-3 (slice 14a) brought them to Godot 4.8 and added `ImageResize.cpp` (Godot's `Image::resize` and its scalers, which 4.8's compressors call). Every file carries Godot's MIT header and its line of origin.

Private to `Runic::Importer`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Importer` (or `Runic::Importer::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
