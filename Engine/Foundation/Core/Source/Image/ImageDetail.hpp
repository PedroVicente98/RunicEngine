#pragma once

// IMP-1, IMP-3 (moved into Core by REN-6 checkpoint 1, step 5): what Image.cpp and ImageResize.cpp share: the level
// arithmetic and the half floats.

#include <cstdint>

#include "Image.hpp"

namespace Runic::Core::Detail {

// A compressed format's block side; ASTC 6x6's and 8x8's.
inline constexpr std::uint32_t kBlockSide = 4;
inline constexpr std::uint32_t kMediumBlockSide = 6;
inline constexpr std::uint32_t kLargeBlockSide = 8;

// IEEE half floats (Godot's Math::half_to_float and make_half_float), for ImageResize.cpp.
float HalfToFloat(std::uint16_t half);
std::uint16_t FloatToHalf(float value);

// Where a level starts and its size in an image of that size and format (Godot's _get_mipmap_offset_and_size: levels
// shrink down to the format's smallest side).
MipmapLevel LevelOf(std::uint32_t width, std::uint32_t height, ImageFormat format, std::uint32_t level);

} // namespace Runic::Core::Detail
