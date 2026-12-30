/**************************************************************************/
/*  renderer_compositor.cpp                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_compositor.cpp, servers/rendering/rendering_server_types.h (get_splash_stretched_screen_rect); rewritten in Runic types.
// See RendererCompositor.hpp.

#include "Scene/RendererCompositor.hpp"

#include <cmath>

namespace Runic::Renderer::Detail {

namespace RenderingServerTypes {

namespace {

// Godot's Vector2::floor.
Math::Vec2 Floor(const Math::Vec2 &v) { return {std::floor(v.x), std::floor(v.y)}; }

} // namespace

Math::Rect GetSplashStretchedScreenRect(const Math::Vec2 &imageSize, const Math::Vec2 &windowSize,
                                        RSE::SplashStretchMode stretchMode) {
    const Math::Vec2 imgsize = imageSize;
    Math::Rect screenrect;
    switch (stretchMode) {
    case RSE::SPLASH_STRETCH_MODE_DISABLED: {
        screenrect.size = imgsize;
        screenrect.position = Floor((windowSize - screenrect.size) / 2.0f);
    } break;
    case RSE::SPLASH_STRETCH_MODE_KEEP: {
        if (windowSize.x > windowSize.y) {
            // Scale horizontally.
            screenrect.size.y = windowSize.y;
            screenrect.size.x = imgsize.x * windowSize.y / imgsize.y;
            screenrect.position.x = (windowSize.x - screenrect.size.x) / 2;
        } else {
            // Scale vertically.
            screenrect.size.x = windowSize.x;
            screenrect.size.y = imgsize.y * windowSize.x / imgsize.x;
            screenrect.position.y = (windowSize.y - screenrect.size.y) / 2;
        }
    } break;
    case RSE::SPLASH_STRETCH_MODE_KEEP_WIDTH: {
        // Scale vertically.
        screenrect.size.x = windowSize.x;
        screenrect.size.y = imgsize.y * windowSize.x / imgsize.x;
        screenrect.position.y = (windowSize.y - screenrect.size.y) / 2;
    } break;
    case RSE::SPLASH_STRETCH_MODE_KEEP_HEIGHT: {
        // Scale horizontally.
        screenrect.size.y = windowSize.y;
        screenrect.size.x = imgsize.x * windowSize.y / imgsize.y;
        screenrect.position.x = (windowSize.x - screenrect.size.x) / 2;
    } break;
    case RSE::SPLASH_STRETCH_MODE_COVER: {
        const double windowAspect = static_cast<double>(windowSize.x) / windowSize.y;
        const double imgAspect = imgsize.x / imgsize.y;

        if (windowAspect > imgAspect) {
            // Scale vertically.
            screenrect.size.x = windowSize.x;
            screenrect.size.y = imgsize.y * windowSize.x / imgsize.x;
            screenrect.position.y = (windowSize.y - screenrect.size.y) / 2;
        } else {
            // Scale horizontally.
            screenrect.size.y = windowSize.y;
            screenrect.size.x = imgsize.x * windowSize.y / imgsize.y;
            screenrect.position.x = (windowSize.x - screenrect.size.x) / 2;
        }
    } break;
    case RSE::SPLASH_STRETCH_MODE_IGNORE: {
        screenrect.size.x = windowSize.x;
        screenrect.size.y = windowSize.y;
    } break;
    }
    return screenrect;
}

} // namespace RenderingServerTypes

bool RendererCompositor::IsXrEnabled() const { return m_XrEnabled; }

RendererCompositor::RendererCompositor() {
    // Godot's singleton check and assignment: no singleton (D58). Its XR block (XRServer's mode, or the
    // xr/shaders/enabled setting) is built only without XR_DISABLED; XR is excluded, so xr_enabled stays false.
}

RendererCompositor::~RendererCompositor() = default;

} // namespace Runic::Renderer::Detail
