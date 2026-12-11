// The sizes of the device's formats (RenderDeviceTypes.hpp).

#include "RenderDeviceTypes.hpp"

namespace Runic::Renderer {

namespace {
constexpr std::uint32_t kByte = 1;
constexpr std::uint32_t kHalf = 2;
constexpr std::uint32_t kWord = 4;
constexpr std::uint32_t kRgba = 4; // channels
} // namespace

std::uint32_t FormatBytes(DataFormat format) {
    switch (format) {
    case DataFormat::Undefined: return 0;
    case DataFormat::R8G8B8A8Unorm:
    case DataFormat::R8G8B8A8Srgb:
    case DataFormat::B8G8R8A8Unorm:
    case DataFormat::B8G8R8A8Srgb: return kRgba * kByte;
    case DataFormat::R16G16B16A16Sfloat: return kRgba * kHalf;
    case DataFormat::R32Uint:
    case DataFormat::R32Sfloat:
    case DataFormat::D32Sfloat: return kWord;
    case DataFormat::R32G32Sfloat: return 2 * kWord;
    case DataFormat::R32G32B32Sfloat: return 3 * kWord;
    case DataFormat::R32G32B32A32Sfloat: return kRgba * kWord;
    }
    return 0;
}

bool IsDepthFormat(DataFormat format) { return format == DataFormat::D32Sfloat; }

} // namespace Runic::Renderer
