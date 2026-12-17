// The sizes of the device's formats (RenderDeviceTypes.hpp).

#include "RenderDeviceTypes.hpp"

namespace Runic::Renderer {

namespace {
constexpr std::uint32_t kByte = 1;
constexpr std::uint32_t kHalf = 2;
constexpr std::uint32_t kWord = 4;
constexpr std::uint32_t kOneChannel = 1;
constexpr std::uint32_t kTwoChannels = 2;
constexpr std::uint32_t kThreeChannels = 3;
constexpr std::uint32_t kFourChannels = 4;
} // namespace

std::uint32_t FormatBytes(DataFormat format) {
    switch (format) {
    case DataFormat::Undefined: return 0;
    case DataFormat::R8Unorm:
        return kOneChannel * kByte;
    case DataFormat::R8G8Unorm:
        return kTwoChannels * kByte;
    case DataFormat::R8G8B8A8Unorm:
    case DataFormat::R8G8B8A8Srgb:
    case DataFormat::B8G8R8A8Unorm:
    case DataFormat::B8G8R8A8Srgb:
    case DataFormat::A2B10G10R10UnormPack32:
        return kFourChannels * kByte;
    case DataFormat::R16Unorm:
    case DataFormat::R16Sfloat:
    case DataFormat::D16Unorm:
        return kOneChannel * kHalf;
    case DataFormat::R16G16Unorm:
    case DataFormat::R16G16Sfloat:
        return kTwoChannels * kHalf;
    case DataFormat::R16G16B16A16Unorm:
    case DataFormat::R16G16B16A16Sfloat:
        return kFourChannels * kHalf;
    case DataFormat::R32Uint:
    case DataFormat::R32Sfloat:
    case DataFormat::D32Sfloat:
        return kOneChannel * kWord;
    case DataFormat::R32G32Uint:
    case DataFormat::R32G32Sfloat:
        return kTwoChannels * kWord;
    case DataFormat::R32G32B32Sfloat:
        return kThreeChannels * kWord;
    case DataFormat::R32G32B32A32Uint:
    case DataFormat::R32G32B32A32Sfloat:
        return kFourChannels * kWord;
    }
    return 0;
}

bool IsDepthFormat(DataFormat format) { return format == DataFormat::D32Sfloat || format == DataFormat::D16Unorm; }

} // namespace Runic::Renderer
