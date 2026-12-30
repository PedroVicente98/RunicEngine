/**************************************************************************/
/*  renderer_scene_occlusion_cull.cpp                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_occlusion_cull.cpp; rewritten in Runic types.
// Contract: ARCHITECTURE.md.

#include "Scene/RendererSceneOcclusionCull.hpp"

#include "Device/ErrorChecks.hpp"
#include "Storage/RendererTextureStorage.hpp"
#include "Storage/RendererUtilities.hpp"

#include <cstddef>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "occlusion culling";

// A size of nothing (Godot's Size2i()), the smallest side of a mip, the one pixel of the last 1x1 mip, the frames
// drawn when no counter is given, and the brightest value of the debug texture's pixels.
const Math::IVec2 kNoSize{0};
constexpr int kMinMipSide = 1;
constexpr int kLastMipPixels = 1;
constexpr std::uint64_t kNoFramesDrawn = 0;
constexpr double kMaxDebugValue = 255;
constexpr bool kNoMipmaps = false;

// RenderingServer's free_rid: nothing for a null id, else the storage that owns it frees it (the utilities, which own
// the textures; an id no storage owns is let go, as Godot's).
void FreeRid(RendererUtilities *utilities, Core::Rid rid) {
    if (!rid.IsValid()) {
        return;
    }
    RUNIC_ERR_FAIL_NULL(utilities);
    utilities->Free(rid);
}

} // namespace

bool RendererSceneOcclusionCull::HZBuffer::s_OcclusionJitterEnabled = false;

void RendererSceneOcclusionCull::HZBuffer::Clear() {
    if (m_Sizes.empty()) {
        return; // Already cleared
    }

    m_Data.clear();
    m_Sizes.clear();
    m_Mips.clear();

    m_DebugData.clear();
    if (m_DebugImage.has_value()) {
        m_DebugImage.reset();
    }

    // Godot's ERR_FAIL_NULL of the rendering server is FreeRid's of the utilities, made when there is a texture to free
    // (a culling given no storages makes none).
    FreeRid(m_Context.utilities, m_DebugTexture);
}

void RendererSceneOcclusionCull::HZBuffer::Resize(const Math::IVec2 &size) {
    m_OcclusionBufferSize = size;

    if (size == kNoSize) {
        Clear();
        return;
    }

    if (!m_Sizes.empty() && size == m_Sizes[0]) {
        return; // Size didn't change
    }

    int mipCount = 0;
    int dataSize = 0;
    int w = size.x;
    int h = size.y;

    while (true) {
        dataSize += h * w;

        w = Max(kMinMipSide, w >> 1);
        h = Max(kMinMipSide, h >> 1);

        mipCount++;

        if (w == kMinMipSide && h == kMinMipSide) {
            dataSize += kLastMipPixels;
            mipCount++;
            break;
        }
    }

    m_Data.resize(static_cast<std::size_t>(dataSize));
    m_Mips.resize(static_cast<std::size_t>(mipCount));
    m_Sizes.resize(static_cast<std::size_t>(mipCount));

    w = size.x;
    h = size.y;
    float *ptr = m_Data.data();

    for (int i = 0; i < mipCount; i++) {
        m_Sizes[i] = Math::IVec2(w, h);
        m_Mips[i] = ptr;

        ptr = &ptr[w * h];
        w = Max(kMinMipSide, w >> 1);
        h = Max(kMinMipSide, h >> 1);
    }

    for (int i = 0; i < dataSize; i++) {
        m_Data[i] = FLT_MAX;
    }

    m_DebugData.resize(static_cast<std::size_t>(m_Sizes[0].x * m_Sizes[0].y));
    if (m_DebugTexture.IsValid()) {
        FreeRid(m_Context.utilities, m_DebugTexture);
        m_DebugTexture = Core::Rid();
    }
}

void RendererSceneOcclusionCull::HZBuffer::UpdateMips() {
    // Keep this up to date as a local to be used for occlusion timers.
    m_OcclusionFrame = m_Context.framesDrawn != nullptr ? *m_Context.framesDrawn : kNoFramesDrawn;

    if (m_Sizes.empty()) {
        return;
    }

    for (std::uint32_t mip = 1; mip < m_Mips.size(); mip++) {
        for (int y = 0; y < m_Sizes[mip].y; y++) {
            for (int x = 0; x < m_Sizes[mip].x; x++) {
                const int prevX = x * 2;
                const int prevY = y * 2;

                const int prevW = m_Sizes[mip - 1].x;
                const int prevH = m_Sizes[mip - 1].y;

                const bool oddW = (prevW % 2) != 0;
                const bool oddH = (prevH % 2) != 0;

                float maxDepth = m_Mips[mip - 1][prevY * m_Sizes[mip - 1].x + prevX];
                // Godot's CHECK_OFFSET.
                const auto checkOffset = [&](int xx, int yy) {
                    maxDepth =
                        Max(maxDepth, m_Mips[mip - 1][Min(prevH - 1, prevY + yy) * prevW + Min(prevW - 1, prevX + xx)]);
                };
                checkOffset(0, 1);
                checkOffset(1, 0);
                checkOffset(1, 1);

                if (oddW) {
                    checkOffset(2, 0);
                    checkOffset(2, 1);
                }

                if (oddH) {
                    checkOffset(0, 2);
                    checkOffset(1, 2);
                }

                if (oddW && oddH) {
                    checkOffset(2, 2);
                }

                m_Mips[mip][y * m_Sizes[mip].x + x] = maxDepth;
            }
        }
    }
}

Core::Rid RendererSceneOcclusionCull::HZBuffer::GetDebugTexture() {
    if (m_Sizes.empty() || m_Sizes[0] == kNoSize) {
        return Core::Rid();
    }
    RUNIC_ERR_FAIL_NULL_V(m_Context.textureStorage, Core::Rid());

    if (!m_DebugImage.has_value()) {
        m_DebugImage.emplace();
    }

    std::uint8_t *ptrw = m_DebugData.data();
    for (std::size_t i = 0; i < m_DebugData.size(); i++) {
        ptrw[i] = static_cast<std::uint8_t>(Min(std::log(1.0 + m_Mips[0][i]) / std::log(1.0 + m_DebugTexRange), 1.0) *
                                            kMaxDebugValue);
    }

    m_DebugImage->SetData(static_cast<std::uint32_t>(m_Sizes[0].x), static_cast<std::uint32_t>(m_Sizes[0].y),
                          kNoMipmaps, Core::ImageFormat::L8, m_DebugData);

    if (!m_DebugTexture.IsValid()) {
        m_DebugTexture = m_Context.textureStorage->TextureAllocate();
        m_Context.textureStorage->Texture2dInitialize(m_DebugTexture, *m_DebugImage);
    } else {
        m_Context.textureStorage->Texture2dUpdate(m_DebugTexture, *m_DebugImage);
    }

    return m_DebugTexture;
}

void RendererSceneOcclusionCull::PrintWarning() {
    if (!m_WarningShown) {
        m_WarningShown = true;
        RUNIC_WARN_PRINT("Occlusion culling is disabled at build-time.");
    }
}

} // namespace Runic::Renderer::Detail
