#pragma once
/**************************************************************************/
/*  color.h                                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/color.h, core/math/color.cpp; rewritten in Runic types.
// Godot's Color: four floats, opaque black by default, with the conversions the Renderer calls (srgb_to_linear in
// Godot's arithmetic, hex). It is the Renderer's color type (Math's ARCHITECTURE.md: color types are the Renderer's
// until several modules share them). A shader value tells a Color from a Math::Vec4 as Godot's Variant does: only a
// Color is converted from sRGB for a source_color uniform (ShaderValue.hpp).

#include <cmath>
#include <cstdint>

namespace Runic::Renderer {

struct Color {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;

    constexpr Color() = default;
    constexpr Color(float red, float green, float blue, float alpha) : r(red), g(green), b(blue), a(alpha) {}
    // Godot's Color(r, g, b): opaque.
    constexpr Color(float red, float green, float blue) : r(red), g(green), b(blue), a(1.0f) {}

    // Godot's operator[]: 0 red, 1 green, 2 blue, 3 alpha.
    constexpr float &operator[](int index) {
        switch (index) {
        case 0:
            return r;
        case 1:
            return g;
        case 2:
            return b;
        default:
            return a;
        }
    }
    constexpr const float &operator[](int index) const {
        switch (index) {
        case 0:
            return r;
        case 1:
            return g;
        case 2:
            return b;
        default:
            return a;
        }
    }

    constexpr bool operator==(const Color &) const = default;

    // srgb_to_linear: the offset's sum and scale in double, the power in float, as Godot computes it; alpha is kept.
    Color SrgbToLinear() const { return Color(SrgbToLinear(r), SrgbToLinear(g), SrgbToLinear(b), a); }

    // hex: 0xRRGGBBAA, each channel over 255.
    static Color Hex(std::uint32_t hex) {
        constexpr std::uint32_t kChannelMask = 0xFF;
        constexpr int kChannelBits = 8;
        constexpr float kChannelMax = 255.0f;
        const float alpha = float(hex & kChannelMask) / kChannelMax;
        hex >>= kChannelBits;
        const float blue = float(hex & kChannelMask) / kChannelMax;
        hex >>= kChannelBits;
        const float green = float(hex & kChannelMask) / kChannelMax;
        hex >>= kChannelBits;
        const float red = float(hex & kChannelMask) / kChannelMax;
        return Color(red, green, blue, alpha);
    }

    // One channel of srgb_to_linear.
    static float SrgbToLinear(float c) {
        constexpr float kLinearLimit = 0.04045f;
        constexpr float kLinearSlope = 1.0f / 12.92f;
        constexpr double kOffset = 0.055;
        constexpr float kGamma = 2.4f;
        return c < kLinearLimit ? c * kLinearSlope : std::pow(float((c + kOffset) * (1.0 / (1.0 + kOffset))), kGamma);
    }
};

} // namespace Runic::Renderer
