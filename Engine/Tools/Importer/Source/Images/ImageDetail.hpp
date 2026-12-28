#pragma once

// IMP-1, IMP-3: what Image.cpp, ImageResize.cpp and ImageCompress.cpp share: the level arithmetic, the half floats and
// the compressors' entry points.

#include <cstdint>

#include "Image.hpp"
#include "Result.hpp"

namespace Runic::Importer::Detail {

// A compressed format's block side; ASTC 6x6's and 8x8's.
inline constexpr std::uint32_t kBlockSide = 4;
inline constexpr std::uint32_t kMediumBlockSide = 6;
inline constexpr std::uint32_t kLargeBlockSide = 8;

// IEEE half floats (Godot's Math::half_to_float and make_half_float), for ImageResize.cpp.
float HalfToFloat(std::uint16_t half);
std::uint16_t FloatToHalf(float value);

// Where a level starts and its size in an image of that size and format (Godot's
// get_image_mipmap_offset_and_dimensions).
MipmapLevel LevelOf(std::uint32_t width, std::uint32_t height, ImageFormat format, std::uint32_t level);

// Godot's EtcpakType, the ones its import uses.
enum class EtcpakType : std::uint8_t { Etc1, Etc2, Etc2Alpha, Etc2R, Etc2Rg, Dxt1, Dxt5, RgtcR, RgtcRg };
// Godot's _determine_dxt_type and _determine_etc_type.
EtcpakType DxtTypeFor(UsedChannels channels);
EtcpakType EtcTypeFor(UsedChannels channels);

// Godot's _compress_etcpak, image_compress_cvtt and _compress_astc.
Core::Result<void> CompressEtcpak(Image &image, EtcpakType type);
Core::Result<void> CompressCvtt(Image &image, UsedChannels channels);
Core::Result<void> CompressAstc(Image &image, UsedChannels channels, CompressProfile profile);

} // namespace Runic::Importer::Detail
