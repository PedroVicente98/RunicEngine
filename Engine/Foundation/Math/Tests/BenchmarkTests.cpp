// MATH-1 Done when: "a GLM matrix costs what Godot's does in the benchmark" (RunicDocs ›
// Godot-derived code › Translating versus rewriting: rotation, scale and position to the 3×4
// matrix the GPU wants, 10,000 objects). The GLM path (ComposeTransform) and the Godot path (a
// Basis of rows from the quaternion and the scale, derived from Godot's set_quaternion_scale, plus
// an origin) each build the matrix the GPU reads. Timings mean something only in an optimized
// build without sanitizers, so elsewhere the test only checks that the two paths agree.
#include "Basis.hpp"
#include "Math.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <vector>

using namespace Runic::Math;

namespace {

constexpr int kObjects = 10000;
constexpr int kRounds = 21; // the median of the rounds is compared
// The GLM path may cost at most this much more than the Godot path ("costs what Godot's does",
// with room for timer noise on a shared machine).
constexpr double kAllowedRatio = 1.5;

#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
constexpr bool kTimingsMeanSomething = true;
#else
constexpr bool kTimingsMeanSomething = false;
#endif

struct Object {
    Vec3 position;
    Quat rotation;
    Vec3 scale;
};

using Gpu3x4 = std::array<Vec4, 3>; // three rows of a 3×4 affine matrix, as GPUs read instances

std::vector<Object> MakeObjects() {
    std::vector<Object> objects(kObjects);
    for (int i = 0; i < kObjects; ++i) {
        const float f = static_cast<float>(i);
        objects[i] = {Vec3(f, f * 0.5f, -f),
                      Normalize(Quat(1.0f, f * 0.001f, f * 0.002f, f * 0.003f)),
                      Vec3(1.0f + f * 0.0001f)};
    }
    return objects;
}

void ComposeGlm(const std::vector<Object> &in, std::vector<Gpu3x4> &out) {
    for (std::size_t i = 0; i < in.size(); ++i) {
        const Mat4 m = ComposeTransform(in[i].position, in[i].rotation, in[i].scale);
        const Mat4 t = Transpose(m);
        out[i] = {t[0], t[1], t[2]};
    }
}

void ComposeGodot(const std::vector<Object> &in, std::vector<Gpu3x4> &out) {
    for (std::size_t i = 0; i < in.size(); ++i) {
        const Basis b = Basis::FromQuatScale(in[i].rotation, in[i].scale);
        const Vec3 &o = in[i].position;
        out[i] = {Vec4(b.rows[0], o.x), Vec4(b.rows[1], o.y), Vec4(b.rows[2], o.z)};
    }
}

template <typename F> double MedianNanosecondsPerObject(F &&compose) {
    const std::vector<Object> objects = MakeObjects();
    std::vector<Gpu3x4> out(objects.size());
    std::array<double, kRounds> rounds{};
    for (double &round : rounds) {
        const auto start = std::chrono::steady_clock::now();
        compose(objects, out);
        const auto stop = std::chrono::steady_clock::now();
        round = std::chrono::duration<double, std::nano>(stop - start).count() / kObjects;
        volatile float sink = out[objects.size() / 2][0][0];
        (void)sink;
    }
    std::nth_element(rounds.begin(), rounds.begin() + kRounds / 2, rounds.end());
    return rounds[kRounds / 2];
}

} // namespace

TEST(MathBenchmark, BothPathsBuildTheSameGpuMatrix) {
    const std::vector<Object> objects = MakeObjects();
    std::vector<Gpu3x4> glmOut(objects.size()), godotOut(objects.size());
    ComposeGlm(objects, glmOut);
    ComposeGodot(objects, godotOut);
    for (std::size_t i = 0; i < objects.size(); i += 997) {
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 4; ++c) {
                EXPECT_NEAR(glmOut[i][r][c], godotOut[i][r][c], 1e-3f * (1.0f + std::abs(godotOut[i][r][c])));
            }
        }
    }
}

TEST(MathBenchmark, AGlmMatrixCostsWhatGodotsDoes) {
    const double glmNs = MedianNanosecondsPerObject(ComposeGlm);
    const double godotNs = MedianNanosecondsPerObject(ComposeGodot);
    std::printf("RUNIC: TRS to a 3x4 matrix, %d objects: GLM %.2f ns, Godot's Basis %.2f ns per object\n",
                kObjects, glmNs, godotNs);
    if (!kTimingsMeanSomething) {
        GTEST_SKIP() << "timings are compared only in an optimized build without sanitizers";
    }
    EXPECT_LE(glmNs, godotNs * kAllowedRatio);
}
