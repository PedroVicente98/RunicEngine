# Runic::Importer › Source/Images

Godot's calls into the GPU-format compressors, as Core's codec table (`Public/ImageCompressors.hpp`), and its PNG and JPEG loaders. Godot's Image itself (its formats, levels, conversion, mipmaps, resize) is Core's since REN-6 (`Engine/Foundation/Core/Source/Image/`, decision D91).

- **Filled by:** IMP-1 (slice 12), IMP-3 (slice 14a), REN-6 (slice 14b)
- **Status:** IMP-1 (slice 12) wrote `ImageCompress.cpp` (Godot's etcpak, cvtt and astcenc modules: the compressors' calls) and `ImageLoaders.cpp` (Godot's PNG driver and libjpeg-turbo loader), with Godot's Image code beside them; IMP-3 (slice 14a) brought them to Godot 4.8. REN-6 (slice 14b, checkpoint 1, step 5) moved `Image.cpp` and `ImageResize.cpp` to Core (D91) and made the compressors the table `ImageCompressors()` returns, which `Core::Image::Compress` takes (Godot's modules set Image's compress hooks; D93). Every file carries Godot's MIT header and its line of origin.

Private to `Runic::Importer`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Importer` (or `Runic::Importer::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
