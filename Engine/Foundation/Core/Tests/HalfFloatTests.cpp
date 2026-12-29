// REN-6 (checkpoint 1, step 5, part 3): Godot's half floats (core/math/math_funcs.h), as Godot's Image and texture
// storage use them: make_half_float truncates, flushes what a half cannot hold normalized to +0 and saturates to
// infinity; halfbits_to_floatbits is exact.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>

#include "HalfFloat.hpp"

using namespace Runic::Core;

static_assert(HalfbitsToFloatbits(0x3C00) == 0x3F800000u, "1.0");
static_assert(HalfbitsToFloatbits(0x8000) == 0x80000000u, "-0.0 keeps its sign");
static_assert(HalfbitsToFloatbits(0x7C00) == 0x7F800000u, "infinity");
static_assert(HalfbitsToFloatbits(0x0001) == 0x33800000u, "the smallest subnormal, 2^-24");

TEST(HalfFloat, MakesGodotsHalves) {
    EXPECT_EQ(MakeHalfFloat(1.0f), 0x3C00); // the depth defaults' texels
    EXPECT_EQ(MakeHalfFloat(-2.0f), 0xC000);
    EXPECT_EQ(MakeHalfFloat(0.5f), 0x3800);
    EXPECT_EQ(MakeHalfFloat(65504.0f), 0x7BFF); // the largest half
    // Truncation, not rounding: 1 + 2^-11 is between two halves and goes down.
    EXPECT_EQ(MakeHalfFloat(1.0f + std::ldexp(1.0f, -11)), 0x3C00);
    // From 2^16 up, infinity (Godot saturates instead of rounding to the largest half).
    EXPECT_EQ(MakeHalfFloat(65536.0f), 0x7C00);
    EXPECT_EQ(MakeHalfFloat(-1.0e9f), 0xFC00);
    // What a half cannot hold normalized (below 2^-14) is +0, even when negative: denormals do not work for 3D.
    EXPECT_EQ(MakeHalfFloat(std::ldexp(1.0f, -15)), 0x0000);
    EXPECT_EQ(MakeHalfFloat(-std::ldexp(1.0f, -15)), 0x0000);
    EXPECT_EQ(MakeHalfFloat(std::ldexp(1.0f, -14)), 0x0400);
    // A NaN stays a NaN.
    const std::uint16_t nan = MakeHalfFloat(std::numeric_limits<float>::quiet_NaN());
    EXPECT_EQ(nan & 0x7C00, 0x7C00);
    EXPECT_NE(nan & 0x03FF, 0);
}

TEST(HalfFloat, ReadsEveryHalfExactly) {
    EXPECT_EQ(HalfToFloat(0x3C00), 1.0f);
    EXPECT_EQ(HalfToFloat(0x3555), 0.333251953125f);
    EXPECT_EQ(HalfToFloat(0x0001), std::ldexp(1.0f, -24));
    EXPECT_TRUE(std::isinf(HalfToFloat(0x7C00)));
    EXPECT_TRUE(std::isnan(HalfToFloat(0x7E00)));
    // Every normal half survives the trip through a float.
    for (std::uint32_t bits = 0x0400; bits < 0x7C00; ++bits) {
        ASSERT_EQ(MakeHalfFloat(HalfToFloat(std::uint16_t(bits))), bits);
    }
}
