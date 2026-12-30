#pragma once

/**************************************************************************/
/*  renderer_compositor.h                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_compositor.h, servers/rendering/rendering_server_types.h (BlitToScreen, get_splash_stretched_screen_rect); rewritten in Runic types.

// Godot's RendererCompositor, the interface between the rendering server and a rendering back end: its storages and
// scene renderer, the frame's start and end, the blit of render targets to a screen and the boot image. The RD
// compositor implements it (RendererCompositorRd). Godot's OpenGL compositor is excluded (the parity table's
// Compatibility row), so the choice between the two (create, its _create_func and RendererCompositorRD's make_current
// and is_viable) is not kept: the RD compositor is made directly. Godot's singleton is not kept (D58): the viewport and
// the rendering server are given the compositor. Godot's static low_end, which make_current sets, is the compositor's
// own; xr_enabled reads the XR server and xr/shaders/enabled, and XR is excluded (built as Godot's XR_DISABLED, the
// parity table's XR row), so it stays false. The getters whose whole body is a later module's go until it comes
// (D131): get_canvas (REN-7), get_fog and get_gi (checkpoint 4), get_light_storage (checkpoint 3) and
// get_particles_storage (checkpoint 6). Godot's RenderingServerTypes::BlitToScreen and
// get_splash_stretched_screen_rect, which blit_render_targets_to_screen and the boot image take, come with it under
// their names. Godot's Rect2 is a Math::Rect, its Rect2i a Math::Rect2i, its Size2 and Vector2 Math::Vec2s and its
// Ref<Image> a Core::Image (D96). Contract: ARCHITECTURE.md.

#include "Color.hpp"
#include "Image.hpp"
#include "Math.hpp"
#include "Rect.hpp"
#include "Rect2i.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Result.hpp"
#include "Rid.hpp"

#include <cstdint>

namespace Runic::Renderer::Detail {

class RendererMaterialStorage;
class RendererMeshStorage;
class RendererSceneRender;
class RendererTextureStorage;
class RendererUtilities;

namespace RenderingServerTypes {

/* COMPOSITOR */

struct BlitToScreen {
    Core::Rid renderTarget;
    Math::Rect srcRect{Math::Vec2(0.0f), Math::Vec2(1.0f)}; // Godot's Rect2(0.0, 0.0, 1.0, 1.0): the whole target
    Math::Rect2i dstRect;

    struct {
        bool useLayer = false;
        std::uint32_t layer = 0;
    } multiView;

    struct {
        // lens distorted parameters for VR
        bool apply = false;
        Math::Vec2 eyeCenter{0.0f};
        float k1 = 0.0f;
        float k2 = 0.0f;
        float upscale = 1.0f;
        float aspectRatio = 1.0f;
    } lensDistortion;
};

/* BACKGROUND */

// Helper for RSE::SplashStretchMode, put here for convenience.
Math::Rect GetSplashStretchedScreenRect(const Math::Vec2 &imageSize, const Math::Vec2 &windowSize,
                                        RSE::SplashStretchMode stretchMode);

} // namespace RenderingServerTypes

class RendererCompositor {
  private:
    bool m_XrEnabled = false;

  protected:
    bool m_BackEnd = false;
    // Godot's static low_end, which the RD compositor's make_current sets to false.
    bool m_LowEnd = false;

  public:
    virtual RendererSceneRender *GetScene() = 0;
    virtual RendererMaterialStorage *GetMaterialStorage() = 0;
    virtual RendererMeshStorage *GetMeshStorage() = 0;
    virtual RendererTextureStorage *GetTextureStorage() = 0;
    virtual RendererUtilities *GetUtilities() = 0;

    virtual void SetBootImageWithStretch(const Core::Image &image, const Color &color,
                                         RSE::SplashStretchMode stretchMode, bool useFilter = true) = 0;

    // Godot's initialize returns nothing; a resource the device refused is reported here (the rendering server's
    // creation fails with it).
    virtual Core::Result<void> Initialize() = 0;
    virtual void BeginFrame(double frameStep) = 0;

    virtual void BlitRenderTargetsToScreen(WindowId screen, const RenderingServerTypes::BlitToScreen *renderTargets,
                                           int amount) = 0;

    virtual bool IsOpengl() = 0;
    virtual void GlEndFrame(bool swapBuffers) = 0;
    virtual void EndFrame(bool present) = 0;
    virtual void Finalize() = 0;
    virtual std::uint64_t GetFrameNumber() const = 0;
    virtual double GetFrameDeltaTime() const = 0;
    virtual double GetTotalTime() const = 0;
    virtual bool CanCreateResourcesAsync() const = 0;

    bool IsLowEnd() const { return m_LowEnd; }
    virtual bool IsXrEnabled() const;

    RendererCompositor();
    virtual ~RendererCompositor();
    RendererCompositor(const RendererCompositor &) = delete;
    RendererCompositor &operator=(const RendererCompositor &) = delete;
};

} // namespace Runic::Renderer::Detail
