#pragma once

/**************************************************************************/
/*  math_funcs.h                                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/math_funcs.h; rewritten in Runic types.

// Godot's half floats (Math::halfbits_to_floatbits, halfptr_to_float, half_to_float, make_half_float), whole: Godot's
// Image and its texture storage read and write 16-bit floats with them. make_half_float truncates the mantissa, flushes
// what a half cannot hold normalized (below 2^-14) to +0 and saturates from 65536 to infinity, as Godot does (MATH-2
// left these to the module that needs them: Core's Image and the Renderer's storage, D98). Contract: ARCHITECTURE.md.

#include <bit>
#include <cstdint>

namespace Runic::Core {

constexpr std::uint32_t HalfbitsToFloatbits(std::uint16_t half) {
    std::uint16_t hExp = (half & 0x7c00u);
    std::uint32_t fSgn = ((std::uint32_t)half & 0x8000u) << 16;
    switch (hExp) {
    case 0x0000u: { /* 0 or subnormal */
        std::uint16_t hSig = (half & 0x03ffu);
        /* Signed zero */
        if (hSig == 0) {
            return fSgn;
        }
        /* Subnormal */
        hSig <<= 1;
        while ((hSig & 0x0400u) == 0) {
            hSig <<= 1;
            hExp++;
        }
        std::uint32_t fExp = ((std::uint32_t)(127 - 15 - hExp)) << 23;
        std::uint32_t fSig = ((std::uint32_t)(hSig & 0x03ffu)) << 13;
        return fSgn + fExp + fSig;
    } break;
    case 0x7c00u: /* inf or NaN */
        /* All-ones exponent and a copy of the significand */
        return fSgn + 0x7f800000u + (((std::uint32_t)(half & 0x03ffu)) << 13);
    default: /* normalized */
        /* Just need to adjust the exponent and shift */
        return fSgn + (((std::uint32_t)(half & 0x7fffu) + 0x1c000u) << 13);
    }
}

inline float HalfptrToFloat(const std::uint16_t *half) { return std::bit_cast<float>(HalfbitsToFloatbits(*half)); }

inline float HalfToFloat(const std::uint16_t half) { return HalfptrToFloat(&half); }

inline std::uint16_t MakeHalfFloat(float value) {
    std::uint32_t x = std::bit_cast<std::uint32_t>(value);
    std::uint32_t sign = (unsigned short)(x >> 31);
    std::uint32_t mantissa;
    std::uint32_t exponent;
    std::uint16_t hf;

    // get mantissa
    mantissa = x & ((1 << 23) - 1);
    // get exponent bits
    exponent = x & (0xFF << 23);
    if (exponent >= 0x47800000) {
        // check if the original single precision float number is a NaN
        if (mantissa && (exponent == (0xFF << 23))) {
            // we have a single precision NaN
            mantissa = (1 << 23) - 1;
        } else {
            // 16-bit half-float representation stores number as Inf
            mantissa = 0;
        }
        hf = (((std::uint16_t)sign) << 15) | (std::uint16_t)((0x1F << 10)) | (std::uint16_t)(mantissa >> 13);
    }
    // check if exponent is <= -15
    else if (exponent <= 0x38000000) {
        /*
        // store a denorm half-float value or zero
        exponent = (0x38000000 - exponent) >> 23;
        mantissa >>= (14 + exponent);

        hf = (((uint16_t)sign) << 15) | (uint16_t)(mantissa);
        */
        hf = 0; // denormals do not work for 3D, convert to zero
    } else {
        hf = (((std::uint16_t)sign) << 15) | (std::uint16_t)((exponent - 0x38000000) >> 13) |
             (std::uint16_t)(mantissa >> 13);
    }

    return hf;
}

} // namespace Runic::Core
