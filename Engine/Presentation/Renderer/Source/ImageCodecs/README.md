# Runic::Renderer › Source/ImageCodecs

Godot's image decompressors, which its bcdec, etcpak and astcenc modules set as Image's decompress hooks in every build: the decompress entries of Core's `ImageCodecs` (`ImageDecompressors()`), which the texture storage passes to `Core::Image::Decompress` when the device cannot sample a compressed format.

- **Filled by:** REN-6 (Phase B, slice 14b, checkpoint 1, step 5, part 2; decision D92)
- **Status:** `ImageDecompressBcdec.cpp` (modules/bcdec/image_decompress_bcdec: BC1 to BC7 through bcdec, pinned at Godot's commit), `ImageDecompressEtcpak.cpp` (modules/etcpak/image_decompress_etcpak: ETC1, ETC2 and EAC through Godot's block decoders, `thirdparty/etcpak/DecodeRGB`, pinned files, D94), `ImageDecompressAstcenc.cpp` (modules/astcenc/image_compress_astcenc's `_decompress_astc`: ASTC through astc-encoder) and `ImageDecompressors.hpp` (their declarations and the hooks' table). Every file carries Godot's MIT header and its line of origin.

Private to `Runic::Renderer`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Renderer::Detail`, shared by the module's files; a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
