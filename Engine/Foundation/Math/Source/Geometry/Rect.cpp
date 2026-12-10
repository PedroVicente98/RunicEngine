/**************************************************************************/
/*  rect2.h                                                               */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/rect2.h; modified.

// The rectangle algorithms of Rect.hpp: Godot's Rect2 (rect2.h) on GLM types.
#include "Rect.hpp"

namespace Runic::Math {

namespace {
constexpr int kAxes = 2;
}

bool Rect::HasPoint(const Vec2 &point) const {
    const Vec2 end = Max();
    for (int i = 0; i < kAxes; ++i) {
        if (point[i] < position[i] || point[i] >= end[i]) {
            return false;
        }
    }
    return true;
}

bool Rect::Intersects(const Rect &other, Borders borders) const {
    const Vec2 end = Max();
    const Vec2 otherEnd = other.Max();
    for (int i = 0; i < kAxes; ++i) {
        if (borders == Borders::kIncluded) {
            if (position[i] > otherEnd[i] || end[i] < other.position[i]) {
                return false;
            }
        } else if (position[i] >= otherEnd[i] || end[i] <= other.position[i]) {
            return false;
        }
    }
    return true;
}

bool Rect::Encloses(const Rect &other) const {
    const Vec2 end = Max();
    const Vec2 otherEnd = other.Max();
    for (int i = 0; i < kAxes; ++i) {
        if (other.position[i] < position[i] || otherEnd[i] > end[i]) {
            return false;
        }
    }
    return true;
}

Rect Rect::Merged(const Rect &other) const {
    return FromMinMax(Math::Min(Min(), other.Min()), Math::Max(Max(), other.Max()));
}

Rect Rect::Intersection(const Rect &other) const {
    if (!Intersects(other)) {
        return Rect{};
    }
    return FromMinMax(Math::Max(position, other.position), Math::Min(Max(), other.Max()));
}

Rect Rect::Grown(float by) const {
    const Vec2 grow(by);
    return {position - grow, size + grow + grow};
}

} // namespace Runic::Math
