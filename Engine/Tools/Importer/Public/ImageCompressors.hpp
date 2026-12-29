#pragma once

// IMP-1, IMP-3; REN-6 checkpoint 1, step 5 (D93): the GPU-format compressors Godot's Image calls, as Core's codec
// table. Godot's etcpak, cvtt and astcenc modules set Image's compress hooks when the editor starts; the Importer hands
// this table to Image::Compress instead: etcpak for S3TC (DXT1, DXT5, RGTC), ETC and ETC2 (with EAC), ConvectionKernels
// for BPTC (BC7, BC6H) and astc-encoder for ASTC, on the CPU. The decompressors are not here: the Renderer has them.

#include "Image.hpp"

namespace Runic::Importer {

// The compress entries of Godot's codec hooks (Core::ImageCodecs); the decompress entries stay unset.
Core::ImageCodecs ImageCompressors();

} // namespace Runic::Importer
