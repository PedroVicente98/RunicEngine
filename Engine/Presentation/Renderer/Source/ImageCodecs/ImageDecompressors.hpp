#pragma once
/**************************************************************************/
/*  image_decompress_bcdec.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/bcdec/image_decompress_bcdec.h, modules/etcpak/image_decompress_etcpak.h, modules/astcenc/image_compress_astcenc.h; rewritten in Runic types.
// REN-6 checkpoint 1, step 5 (D92): Godot's image decompressors, which its bcdec, etcpak and astcenc modules set as
// Image's decompress hooks in every build; the texture storage decompresses a format the device cannot sample with
// them. Each takes an image of its family and leaves it uncompressed, its size and mipmaps kept.

#include "Image.hpp"

namespace Runic::Renderer::Detail {

// Godot's image_decompress_bcdec (modules/bcdec): DXT1, DXT3, DXT5 and DXT5_RA_AS_RG to RGBA8, RGTC to R8 and RG8,
// BC6H to RGBH, BC7 to RGBA8.
void ImageDecompressBcdec(Core::Image &image);
// Godot's _decompress_etc (modules/etcpak): ETC1 and ETC2 RGB, RGBA and RA_AS_RG, and EAC R11 and RG11, to RGBA8.
void DecompressEtc(Core::Image &image);
// Godot's _decompress_astc (modules/astcenc): ASTC 4x4, 6x6 and 8x8 to RGBA8, their HDR forms to RGBAH.
void DecompressAstc(Core::Image &image);

// The decompress entries of Godot's codec hooks, as Godot's bcdec, etcpak and astcenc modules set them: bcdec for BC
// and BPTC, etcpak for ETC1 and ETC2, astcenc for ASTC.
Core::ImageCodecs ImageDecompressors();

} // namespace Runic::Renderer::Detail
