#pragma once

/**************************************************************************/
/*  render_scene_buffers.h                                                */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/render_scene_buffers.h; rewritten in Runic types.

// Godot's RenderSceneBuffersConfiguration (what a viewport asks of its render buffers: the render target, the internal
// and target sizes, the views, the 3D scaling, MSAA and screen-space antialiasing, the samplers' mipmap bias and
// anisotropy, TAA and debanding) and RenderSceneBuffers, the interface the renderer's buffers implement
// (RenderSceneBuffersRd). Godot's RefCounted is a class held by a std::shared_ptr (the configuration a value the
// viewport fills), its Size2i a Math::IVec2; the
// _bind_methods of render_scene_buffers.cpp are ClassDB's bindings for scripts, not taken. Contract: ARCHITECTURE.md.

#include "Math.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"

#include <cstdint>

namespace Runic::Renderer::Detail {

class RenderSceneBuffersConfiguration {
  private:
    Core::Rid m_RenderTarget;

    Math::IVec2 m_InternalSize{0, 0};
    Math::IVec2 m_TargetSize{0, 0};
    std::uint32_t m_ViewCount = 1;

    RSE::ViewportScaling3DMode m_Scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_OFF;
    RSE::ViewportMSAA m_Msaa3d = RSE::VIEWPORT_MSAA_DISABLED;
    RSE::ViewportScreenSpaceAA m_ScreenSpaceAa = RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED;
    RSE::ViewportAnisotropicFiltering m_AnisotropicFilteringLevel = RSE::VIEWPORT_ANISOTROPY_4X;

    float m_FsrSharpness = 0.0f;
    float m_TextureMipmapBias = 0.0f;
    bool m_UseTaa = false;
    bool m_UseDebanding = false;

  public:
    Core::Rid GetRenderTarget() const { return m_RenderTarget; }
    void SetRenderTarget(Core::Rid renderTarget) { m_RenderTarget = renderTarget; }

    Math::IVec2 GetInternalSize() const { return m_InternalSize; }
    void SetInternalSize(Math::IVec2 internalSize) { m_InternalSize = internalSize; }

    Math::IVec2 GetTargetSize() const { return m_TargetSize; }
    void SetTargetSize(Math::IVec2 targetSize) { m_TargetSize = targetSize; }

    std::uint32_t GetViewCount() const { return m_ViewCount; }
    void SetViewCount(std::uint32_t viewCount) { m_ViewCount = viewCount; }

    RSE::ViewportScaling3DMode GetScaling3dMode() const { return m_Scaling3dMode; }
    void SetScaling3dMode(RSE::ViewportScaling3DMode scaling3dMode) { m_Scaling3dMode = scaling3dMode; }

    RSE::ViewportMSAA GetMsaa3d() const { return m_Msaa3d; }
    void SetMsaa3d(RSE::ViewportMSAA msaa3d) { m_Msaa3d = msaa3d; }

    RSE::ViewportScreenSpaceAA GetScreenSpaceAa() const { return m_ScreenSpaceAa; }
    void SetScreenSpaceAa(RSE::ViewportScreenSpaceAA screenSpaceAa) { m_ScreenSpaceAa = screenSpaceAa; }

    float GetFsrSharpness() const { return m_FsrSharpness; }
    void SetFsrSharpness(float fsrSharpness) { m_FsrSharpness = fsrSharpness; }

    float GetTextureMipmapBias() const { return m_TextureMipmapBias; }
    void SetTextureMipmapBias(float textureMipmapBias) { m_TextureMipmapBias = textureMipmapBias; }

    RSE::ViewportAnisotropicFiltering GetAnisotropicFilteringLevel() const { return m_AnisotropicFilteringLevel; }
    void SetAnisotropicFilteringLevel(RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel) {
        m_AnisotropicFilteringLevel = anisotropicFilteringLevel;
    }

    bool GetUseTaa() const { return m_UseTaa; }
    void SetUseTaa(bool useTaa) { m_UseTaa = useTaa; }

    bool GetUseDebanding() const { return m_UseDebanding; }
    void SetUseDebanding(bool useDebanding) { m_UseDebanding = useDebanding; }

    RenderSceneBuffersConfiguration() = default;
};

class RenderSceneBuffers {
  public:
    RenderSceneBuffers() = default;
    virtual ~RenderSceneBuffers() = default;
    RenderSceneBuffers(const RenderSceneBuffers &) = delete;
    RenderSceneBuffers &operator=(const RenderSceneBuffers &) = delete;

    virtual void Configure(const RenderSceneBuffersConfiguration *config) = 0;

    // for those settings that are unlikely to require buffers to be recreated, we'll add setters
    virtual void SetFsrSharpness(float fsrSharpness) = 0;
    virtual void SetTextureMipmapBias(float textureMipmapBias) = 0;
    virtual void SetAnisotropicFilteringLevel(RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel) = 0;
    virtual void SetUseDebanding(bool useDebanding) = 0;
};

} // namespace Runic::Renderer::Detail
