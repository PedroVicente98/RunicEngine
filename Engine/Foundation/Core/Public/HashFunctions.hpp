#pragma once
/**************************************************************************/
/*  hashfuncs.h                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/templates/hashfuncs.h; rewritten in Runic types.

// Godot's MurmurHash3 helpers the ported code hashes with (hash_murmur3_one_32, hash_murmur3_one_64, hash_fmix32), with
// Godot's seed, so a ported hash gives Godot's values. Godot's other hash helpers arrive with their first user.
// MurmurHash3 is public domain software; its author disclaims all copyright to the code.

#include <cstdint>

namespace Runic::Core {

// Godot's HASH_MURMUR3_SEED.
inline constexpr std::uint32_t kHashMurmur3Seed = 0x7F07C65;

// Godot's hash_murmur3_one_32: one 32-bit value folded into the hash.
constexpr std::uint32_t HashMurmur3One32(std::uint32_t in, std::uint32_t seed = kHashMurmur3Seed) {
    in *= 0xcc9e2d51;
    in = (in << 15) | (in >> 17);
    in *= 0x1b873593;

    seed ^= in;
    seed = (seed << 13) | (seed >> 19);
    seed = seed * 5 + 0xe6546b64;

    return seed;
}

// Godot's hash_murmur3_one_64: the low 32 bits, then the high 32 bits.
constexpr std::uint32_t HashMurmur3One64(std::uint64_t in, std::uint32_t seed = kHashMurmur3Seed) {
    seed = HashMurmur3One32(static_cast<std::uint32_t>(in & 0xFFFFFFFF), seed);
    return HashMurmur3One32(static_cast<std::uint32_t>(in >> 32), seed);
}

// Godot's hash_fmix32: MurmurHash3's finalizer.
constexpr std::uint32_t HashFmix32(std::uint32_t h) {
    h ^= h >> 16;
    h *= 0x85ebca6b;
    h ^= h >> 13;
    h *= 0xc2b2ae35;
    h ^= h >> 16;

    return h;
}

} // namespace Runic::Core
