// REN-6 checkpoint 2, step 2: Godot's occlusion culling (servers/rendering/renderer_scene_occlusion_cull and its
// raycast module's raycast_occlusion_cull) in Runic types. Godot has no test of it: these check the depth buffer's mip
// chain and its occlusion test of boxes with the timers, the projection's jitter, the rays cast against occluders on
// Embree (on the calling thread and on a pool of workers, through each of Godot's ways of splitting the work), a
// scenario's changes reaching its double-buffered scenes, and that Embree starts no thread of its own (D159). The
// buffer a viewport sizes and its debug texture are in RendererViewportTests.
#include "OcclusionCullTestAccess.hpp"
#include "RidOwner.hpp"
#include "Scene/RaycastOcclusionCull.hpp"
#include "Scene/RendererSceneOcclusionCull.hpp"
#include "Scene/SceneMath.hpp"
#include "WorkerPool.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <random>
#include <thread>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;

namespace {

using HZBuffer = RendererSceneOcclusionCull::HZBuffer;
using Access = OcclusionCullTestAccess;
using Context = RendererSceneOcclusionCull::Context;

constexpr float kNear = 0.05f;
constexpr float kFar = 100.0f;
constexpr float kFovY = 90.0f;
constexpr float kWallDepth = 10.0f;

// A camera at the origin looking down -Z (Godot's Camera3D at rest), its own inverse.
const Math::Mat4 kCameraAtRest{1.0f};

Math::Mat4 Translated(const Math::Vec3 &offset) {
    Math::Mat4 transform{1.0f};
    transform[3] = Math::Vec4(offset, 1.0f);
    return transform;
}

// Godot's bounds[6]: a box's minimum, then its maximum.
struct Box {
    float bounds[6];
};

Box MakeBox(const Math::Vec3 &min, const Math::Vec3 &max) { return {{min.x, min.y, min.z, max.x, max.y, max.z}}; }

struct Mesh {
    std::vector<Math::Vec3> vertices;
    std::vector<std::int32_t> indices;
};

// A square facing the camera at depth z, of half side `half`: two triangles.
Mesh Square(float z, float half) {
    return {{{-half, -half, z}, {half, -half, z}, {half, half, z}, {-half, half, z}}, {0, 1, 2, 0, 2, 3}};
}

// The same square as a grid of side x side vertices.
Mesh Grid(float z, float half, int side) {
    Mesh mesh;
    for (int y = 0; y < side; y++) {
        for (int x = 0; x < side; x++) {
            const float u = static_cast<float>(x) / static_cast<float>(side - 1);
            const float v = static_cast<float>(y) / static_cast<float>(side - 1);
            mesh.vertices.emplace_back(-half + 2.0f * half * u, -half + 2.0f * half * v, z);
        }
    }
    for (int y = 0; y + 1 < side; y++) {
        for (int x = 0; x + 1 < side; x++) {
            const int corner = y * side + x;
            mesh.indices.insert(mesh.indices.end(),
                                {corner, corner + 1, corner + side + 1, corner, corner + side + 1, corner + side});
        }
    }
    return mesh;
}

Math::Mat4 PerspectiveFor(const Math::IVec2 &bufferSize) {
    return Perspective(kFovY, static_cast<float>(bufferSize.x) / static_cast<float>(bufferSize.y), kNear, kFar);
}

// What a ray that meets nothing keeps: Godot's reach, 5% past the far plane.
float Reach(const Math::Mat4 &projection) { return ZFar(projection) * 1.05f; }

// The distance a buffer's ray finds to a wall facing the camera at rest at `depth`, with a 90 degree field of view:
// the ray goes from the camera through the pixel's centre on the near plane, depth / cos(its angle to the view axis).
float WallDistance(int x, int y, const Math::IVec2 &size, float depth) {
    const double aspect = static_cast<double>(size.x) / size.y;
    const double u = (x + 0.5) / size.x;
    const double v = (y + 0.5) / size.y;
    const double sideways = aspect * (2.0 * u - 1.0);
    const double upwards = 2.0 * v - 1.0;
    return static_cast<float>(depth * std::sqrt(sideways * sideways + upwards * upwards + 1.0));
}

// What the scene cull and a viewport make: a scenario with one occluder instance and a buffer on it.
struct OcclusionScene {
    RaycastOcclusionCull &cull;
    Core::RidOwner<int, false> ids; // the scene cull's and the viewports' ids
    Core::Rid scenario, instance, buffer, occluder;
    Math::IVec2 size;

    OcclusionScene(RaycastOcclusionCull &culling, const Math::IVec2 &bufferSize, const Mesh &mesh)
        : cull(culling), size(bufferSize) {
        scenario = ids.MakeRid(0);
        instance = ids.MakeRid(0);
        buffer = ids.MakeRid(0);
        cull.AddScenario(scenario);
        occluder = cull.OccluderAllocate();
        cull.OccluderInitialize(occluder);
        cull.OccluderSetMesh(occluder, mesh.vertices, mesh.indices);
        cull.ScenarioSetInstance(scenario, instance, occluder, kCameraAtRest, true);
        cull.AddBuffer(buffer);
        cull.BufferSetScenario(buffer, scenario);
        cull.BufferSetSize(buffer, bufferSize);
    }

    ~OcclusionScene() {
        cull.RemoveBuffer(buffer);
        cull.RemoveScenario(scenario);
        if (cull.IsOccluder(occluder)) {
            cull.FreeOccluder(occluder);
        }
        ids.Free(scenario);
        ids.Free(instance);
        ids.Free(buffer);
    }

    OcclusionScene(const OcclusionScene &) = delete;
    OcclusionScene &operator=(const OcclusionScene &) = delete;

    void Update(const Math::Mat4 &projection, bool orthogonal = false) {
        cull.BufferUpdate(buffer, kCameraAtRest, projection, orthogonal);
    }

    // The update that builds a change and the one that casts the rays at it, its commit finished in between.
    void Settle(const Math::Mat4 &projection, bool orthogonal = false) {
        Update(projection, orthogonal);
        Access::FinishCommit(cull, scenario);
        Update(projection, orthogonal);
    }

    HZBuffer &Buffer() { return *cull.BufferGetPtr(buffer); }

    float Depth(int x, int y) { return Access::Mip(Buffer(), 0)[y * size.x + x]; }
};

void ExpectWallAt(OcclusionScene &scene, float depth) {
    for (int y = 0; y < scene.size.y; y++) {
        for (int x = 0; x < scene.size.x; x++) {
            const float expected = WallDistance(x, y, scene.size, depth);
            EXPECT_NEAR(scene.Depth(x, y), expected, expected * 1e-4f) << "pixel " << x << ", " << y;
        }
    }
}

void ExpectNothingHit(OcclusionScene &scene, const Math::Mat4 &projection) {
    for (int y = 0; y < scene.size.y; y++) {
        for (int x = 0; x < scene.size.x; x++) {
            EXPECT_EQ(scene.Depth(x, y), Reach(projection)) << "pixel " << x << ", " << y;
        }
    }
}

// The jitter's switch is the scene cull's static; each test that turns it on puts it back.
struct JitterSwitch {
    explicit JitterSwitch(bool enabled) { HZBuffer::s_OcclusionJitterEnabled = enabled; }
    ~JitterSwitch() { HZBuffer::s_OcclusionJitterEnabled = false; }
    JitterSwitch(const JitterSwitch &) = delete;
    JitterSwitch &operator=(const JitterSwitch &) = delete;
};

} // namespace

// A buffer is Godot's chain of mips, each half the one before (at least one pixel a side) down to 1x1, every depth at
// FLT_MAX (nothing seen); resizing to the same size keeps the depths, to no size empties it.
TEST(OcclusionCullBuffer, AResizedBufferIsGodotsChainOfMipsAtTheFarthestDepth) {
    HZBuffer buffer;
    EXPECT_TRUE(buffer.IsEmpty());

    buffer.Resize({13, 6});
    EXPECT_FALSE(buffer.IsEmpty());
    EXPECT_EQ(buffer.GetOcclusionBufferSize(), Math::IVec2(13, 6));
    const std::vector<Math::IVec2> expected = {{13, 6}, {6, 3}, {3, 1}, {1, 1}};
    EXPECT_EQ(Access::Sizes(buffer), expected);
    for (std::size_t mip = 0; mip < expected.size(); mip++) {
        for (int i = 0; i < expected[mip].x * expected[mip].y; i++) {
            EXPECT_EQ(Access::Mip(buffer, mip)[i], FLT_MAX);
        }
    }

    Access::Mip(buffer, 0)[0] = 5.0f;
    buffer.Resize({13, 6});
    EXPECT_EQ(Access::Mip(buffer, 0)[0], 5.0f);

    // A buffer of one pixel has two mips of one pixel (Godot's loop adds the last 1x1 once it reaches it).
    buffer.Resize({1, 1});
    EXPECT_EQ(Access::Sizes(buffer), (std::vector<Math::IVec2>{{1, 1}, {1, 1}}));
    buffer.Resize({16, 16});
    EXPECT_EQ(Access::Sizes(buffer), (std::vector<Math::IVec2>{{16, 16}, {8, 8}, {4, 4}, {2, 2}, {1, 1}}));

    buffer.Resize({0, 0});
    EXPECT_TRUE(buffer.IsEmpty());
    EXPECT_EQ(buffer.GetOcclusionBufferSize(), Math::IVec2(0, 0));
    EXPECT_FALSE(buffer.GetDebugTexture().IsValid());
}

// Each mip pixel keeps the farthest of the 2x2 pixels below it, and of the row and column after them when the level
// below has an odd side (Godot's CHECK_OFFSET), so the last mip is the farthest depth of all.
TEST(OcclusionCullBuffer, EachMipKeepsTheFarthestDepthBelowIt) {
    std::mt19937 random(7);
    std::uniform_real_distribution<float> depth(0.1f, 100.0f);
    for (const Math::IVec2 size :
         {Math::IVec2(13, 6), Math::IVec2(7, 9), Math::IVec2(16, 8), Math::IVec2(1, 5), Math::IVec2(5, 3)}) {
        HZBuffer buffer;
        buffer.Resize(size);
        float farthest = 0.0f;
        for (int i = 0; i < size.x * size.y; i++) {
            Access::Mip(buffer, 0)[i] = depth(random);
            farthest = std::max(farthest, Access::Mip(buffer, 0)[i]);
        }
        buffer.UpdateMips();

        const std::vector<Math::IVec2> &sizes = Access::Sizes(buffer);
        for (std::size_t mip = 1; mip < sizes.size(); mip++) {
            const Math::IVec2 below = sizes[mip - 1];
            const int spanX = below.x % 2 != 0 ? 3 : 2;
            const int spanY = below.y % 2 != 0 ? 3 : 2;
            for (int y = 0; y < sizes[mip].y; y++) {
                for (int x = 0; x < sizes[mip].x; x++) {
                    float expected = 0.0f;
                    for (int dy = 0; dy < spanY; dy++) {
                        for (int dx = 0; dx < spanX; dx++) {
                            const int bx = std::min(below.x - 1, 2 * x + dx);
                            const int by = std::min(below.y - 1, 2 * y + dy);
                            expected = std::max(expected, Access::Mip(buffer, mip - 1)[by * below.x + bx]);
                        }
                    }
                    EXPECT_EQ(Access::Mip(buffer, mip)[y * sizes[mip].x + x], expected)
                        << "size " << size.x << "x" << size.y << ", mip " << mip << ", pixel " << x << ", " << y;
                }
            }
        }
        EXPECT_EQ(Access::Mip(buffer, sizes.size() - 1)[0], farthest) << "size " << size.x << "x" << size.y;
    }
}

// A box is occluded when every depth sampled around the rectangle it covers is nearer than its nearest point: behind
// a wall it is, before it or beside it in what the rays did not meet it is not; a box holding the camera or reaching
// behind the near plane is never occluded, nor is any box when the buffer is empty.
TEST(OcclusionCullBuffer, ABoxBehindTheDepthsIsOccluded) {
    const Math::Mat4 projection = Perspective(kFovY, 1.0f, kNear, kFar);
    const Math::Vec3 camera(0.0f);
    std::uint64_t timeout = 0;
    const auto occluded = [&](const HZBuffer &buffer, const Box &box) {
        return buffer.IsOccluded(box.bounds, camera, kCameraAtRest, projection, kNear, false, timeout);
    };

    HZBuffer buffer;
    const Box behind = MakeBox({-1.0f, -1.0f, -21.0f}, {1.0f, 1.0f, -20.0f});
    EXPECT_FALSE(occluded(buffer, behind)); // empty

    buffer.Resize({16, 16});
    // The left half of the view meets a wall at 10, the right half nothing.
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            Access::Mip(buffer, 0)[y * 16 + x] = x < 8 ? kWallDepth : FLT_MAX;
        }
    }
    buffer.UpdateMips();

    const Box behindOnTheLeft = MakeBox({-6.0f, -1.0f, -21.0f}, {-4.0f, 1.0f, -20.0f});
    const Box beforeOnTheLeft = MakeBox({-3.0f, -1.0f, -6.0f}, {-2.0f, 1.0f, -5.0f});
    const Box behindInTheMiddle = MakeBox({-1.0f, -1.0f, -21.0f}, {1.0f, 1.0f, -20.0f});
    const Box behindOnTheRight = MakeBox({4.0f, -1.0f, -21.0f}, {6.0f, 1.0f, -20.0f});
    const Box holdingTheCamera = MakeBox({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f});
    const Box behindTheCamera = MakeBox({-1.0f, -1.0f, 1.0f}, {1.0f, 1.0f, 2.0f});
    const Box acrossTheNearPlane = MakeBox({-6.0f, -1.0f, -21.0f}, {-4.0f, 1.0f, -kNear * 0.5f});
    EXPECT_TRUE(occluded(buffer, behindOnTheLeft));
    EXPECT_FALSE(occluded(buffer, beforeOnTheLeft));
    EXPECT_FALSE(occluded(buffer, behindInTheMiddle)); // its samples reach the right half
    EXPECT_FALSE(occluded(buffer, behindOnTheRight));
    EXPECT_FALSE(occluded(buffer, holdingTheCamera));
    EXPECT_FALSE(occluded(buffer, behindTheCamera));
    EXPECT_FALSE(occluded(buffer, acrossTheNearPlane));
    // A wide box is sampled at a coarse mip: across the whole view, it meets the right half's nothing.
    EXPECT_FALSE(occluded(buffer, MakeBox({-40.0f, -40.0f, -60.0f}, {40.0f, 40.0f, -50.0f})));

    // The timer is left alone with the jitter off.
    EXPECT_EQ(timeout, 0u);
}

// With an orthogonal camera, a box's depth is its nearest corner's along the view axis.
TEST(OcclusionCullBuffer, AnOrthogonalCameraTestsTheNearestCorner) {
    const Math::Mat4 projection = Orthogonal(-8.0f, 8.0f, -8.0f, 8.0f, kNear, kFar);
    std::uint64_t timeout = 0;
    HZBuffer buffer;
    buffer.Resize({16, 16});
    std::fill_n(Access::Mip(buffer, 0), 256, kWallDepth);
    buffer.UpdateMips();
    const auto occluded = [&](const Box &box) {
        return buffer.IsOccluded(box.bounds, Math::Vec3(0.0f), kCameraAtRest, projection, kNear, true, timeout);
    };
    EXPECT_TRUE(occluded(MakeBox({2.0f, 2.0f, -21.0f}, {3.0f, 3.0f, -20.0f})));
    EXPECT_FALSE(occluded(MakeBox({2.0f, 2.0f, -6.0f}, {3.0f, 3.0f, -5.0f})));
    // Off to the side and far, a perspective camera's distance would be larger than the depth along the axis.
    EXPECT_FALSE(occluded(MakeBox({6.0f, 6.0f, -9.0f}, {7.0f, 7.0f, -8.0f})));
}

// With the jitter on, a box the rays saw stays shown for nine frames after the buffer's frame (Godot's occlusion
// timers), then is occluded while it stays hidden; with it off, the timers are not used.
TEST(OcclusionCullBuffer, WithTheJitterABoxStaysShownNineFramesAfterItWasSeen) {
    const Math::Mat4 projection = Perspective(kFovY, 1.0f, kNear, kFar);
    std::uint64_t frames = 100;
    HZBuffer buffer(Context{.framesDrawn = &frames});
    buffer.Resize({16, 16});
    std::fill_n(Access::Mip(buffer, 0), 256, kWallDepth);
    buffer.UpdateMips();
    EXPECT_EQ(Access::OcclusionFrame(buffer), 100u);

    const Box before = MakeBox({-1.0f, -1.0f, -6.0f}, {1.0f, 1.0f, -5.0f});
    const Box behind = MakeBox({-1.0f, -1.0f, -21.0f}, {1.0f, 1.0f, -20.0f});
    std::uint64_t timeout = 0;
    const auto occluded = [&](const Box &box) {
        return buffer.IsOccluded(box.bounds, Math::Vec3(0.0f), kCameraAtRest, projection, kNear, false, timeout);
    };

    {
        const JitterSwitch jitter(true);
        EXPECT_FALSE(occluded(before));
        EXPECT_EQ(timeout, 109u);
        EXPECT_FALSE(occluded(behind)); // moved behind: still shown
        frames = 108;
        buffer.UpdateMips();
        EXPECT_FALSE(occluded(behind));
        EXPECT_EQ(timeout, 109u);
        frames = 109;
        buffer.UpdateMips();
        EXPECT_TRUE(occluded(behind));
        EXPECT_EQ(timeout, 0u);
        EXPECT_TRUE(occluded(behind));
    }

    timeout = 200;
    EXPECT_TRUE(occluded(behind));
    EXPECT_EQ(timeout, 200u);
}

// Godot's jitter moves the rays by one of nine sub-pixel offsets a frame, two thirds of a pixel at most: none on the
// ninth; none with the setting off or a buffer of no size. The frame count is cut to 32 bits with its sign, as Godot's
// int32_t: past 2^31 frames the phases are negative and no jitter is given (switch default).
TEST(RaycastOcclusionCull, TheJitterCyclesGodotsNinePhases) {
    std::uint64_t frames = 0;
    RaycastOcclusionCull cull(Context{.framesDrawn = &frames});
    const Math::Rect rect{{-4.0f, -2.0f}, {8.0f, 4.0f}};
    const Math::IVec2 bufferSize(16, 8);
    const Math::Vec2 pixel(4.0f / 16.0f, 2.0f / 8.0f);
    const Math::Vec2 phases[9] = {{0.0f, 0.0f},   {-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f},
                                  {-0.5f, -0.5f}, {0.5f, -0.5f},  {-0.5f, 0.5f}, {0.5f, 0.5f}};
    for (std::uint64_t frame = 0; frame < 18; frame++) {
        frames = frame;
        const Math::Vec2 expected = phases[frame % 9] * pixel * 0.66f;
        const Math::Vec2 jitter = Access::Jitter(cull, rect, bufferSize);
        EXPECT_FLOAT_EQ(jitter.x, expected.x) << "frame " << frame;
        EXPECT_FLOAT_EQ(jitter.y, expected.y) << "frame " << frame;
    }
    frames = 1;
    EXPECT_EQ(Access::Jitter(cull, rect, Math::IVec2(0, 8)), Math::Vec2(0.0f));

    frames = (std::uint64_t(1) << 32) + 5;
    EXPECT_FLOAT_EQ(Access::Jitter(cull, rect, bufferSize).x, (phases[5] * pixel * 0.66f).x);
    frames = (std::uint64_t(1) << 31) + 1; // phase 3 counted unsigned
    EXPECT_EQ(Access::Jitter(cull, rect, bufferSize), Math::Vec2(0.0f));

    RaycastOcclusionCull still(Context{.framesDrawn = &frames},
                               RaycastOcclusionCull::Settings{.jitterProjection = false});
    frames = 1;
    EXPECT_EQ(Access::Jitter(still, rect, bufferSize), Math::Vec2(0.0f));
}

// A buffer's rays meet the occluders of its scenario's scene: the update after an occluder is placed builds the scene
// and still casts at the one before it (none: the rays keep their reach), the next one casts at it; a box behind the
// occluder is then occluded. Embree's device is made by the first scene built, with Godot's threads setting.
TEST(RaycastOcclusionCull, TheRaysMeetAnOccluderFromTheUpdateAfterItsCommit) {
    RaycastOcclusionCull cull{Context{}};
    EXPECT_FALSE(Access::HasDevice(cull));
    const Math::IVec2 size(10, 6); // tiles of 4x4 rays past its edges
    OcclusionScene scene(cull, size, Square(-kWallDepth, 100.0f));
    const Math::Mat4 projection = PerspectiveFor(size);

    scene.Update(projection);
    EXPECT_TRUE(Access::HasDevice(cull));
    const int processors = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    EXPECT_EQ(Access::EmbreeThreads(cull), static_cast<std::uint32_t>(std::max(1, processors - 2)));
    EXPECT_TRUE(Access::CommitStarted(cull, scene.scenario));
    ExpectNothingHit(scene, projection);

    scene.Update(projection);
    EXPECT_FALSE(Access::CommitStarted(cull, scene.scenario));
    EXPECT_EQ(Access::CurrentScene(cull, scene.scenario), 1);
    ExpectWallAt(scene, kWallDepth);

    std::uint64_t timeout = 0;
    const Box behind = MakeBox({-1.0f, -1.0f, -21.0f}, {1.0f, 1.0f, -20.0f});
    const Box before = MakeBox({-1.0f, -1.0f, -6.0f}, {1.0f, 1.0f, -5.0f});
    const float aspect = static_cast<float>(size.x) / static_cast<float>(size.y);
    const Math::Mat4 boxProjection = Perspective(kFovY, aspect, kNear, kFar);
    EXPECT_TRUE(scene.Buffer().IsOccluded(behind.bounds, Math::Vec3(0.0f), kCameraAtRest, boxProjection, kNear, false,
                                          timeout));
    EXPECT_FALSE(scene.Buffer().IsOccluded(before.bounds, Math::Vec3(0.0f), kCameraAtRest, boxProjection, kNear, false,
                                           timeout));
}

// An orthogonal camera's rays are parallel, from the near plane: every ray meets a wall facing it at its depth.
TEST(RaycastOcclusionCull, AnOrthogonalCamerasRaysAreParallel) {
    RaycastOcclusionCull cull{Context{}};
    const Math::IVec2 size(8, 4);
    OcclusionScene scene(cull, size, Square(-kWallDepth, 100.0f));
    const Math::Mat4 projection = Orthogonal(-4.0f, 4.0f, -2.0f, 2.0f, kNear, kFar);
    scene.Settle(projection, true);
    for (int y = 0; y < size.y; y++) {
        for (int x = 0; x < size.x; x++) {
            EXPECT_NEAR(scene.Depth(x, y), kWallDepth, kWallDepth * 1e-5f) << "pixel " << x << ", " << y;
        }
    }
}

// On a pool, the rays are cast a tile a task, the camera's rays made in a group a thread, a large mesh's vertices
// placed in a group a thread, and many instances updated an instance a task (Godot's thresholds: more than 1024
// vertices, more than 128 instances a thread); each way finds the depths the calling thread finds alone.
TEST(RaycastOcclusionCull, APoolFindsTheDepthsTheCallingThreadFinds) {
    Core::WorkerPool pool(Core::WorkerPoolSpec{.workers = 4});
    const Math::IVec2 size(8, 8);
    const Math::Mat4 projection = PerspectiveFor(size);

    for (Core::WorkerPool *workers : {static_cast<Core::WorkerPool *>(nullptr), &pool}) {
        SCOPED_TRACE(workers != nullptr ? "on a pool of 4" : "on the calling thread");
        RaycastOcclusionCull cull(Context{.workerPool = workers});
        {
            OcclusionScene square(cull, size, Square(-kWallDepth, 100.0f));
            square.Settle(projection);
            ExpectWallAt(square, kWallDepth);
        }
        {
            const Mesh grid = Grid(-kWallDepth, 100.0f, 40); // 1600 vertices
            OcclusionScene large(cull, size, grid);
            large.Settle(projection);
            ExpectWallAt(large, kWallDepth);
        }
        {
            // 600 tiles of one occluder, each its own instance, overlapping into a wall.
            OcclusionScene tiles(cull, size, Square(0.0f, 0.55f));
            Core::RidOwner<int, false> ids;
            std::vector<Core::Rid> instances;
            for (int y = 0; y < 20; y++) {
                for (int x = 0; x < 30; x++) {
                    const Core::Rid instance = ids.MakeRid(0);
                    instances.push_back(instance);
                    cull.ScenarioSetInstance(tiles.scenario, instance, tiles.occluder,
                                             Translated({-14.5f + x, -9.5f + y, -kWallDepth}), true);
                }
            }
            cull.ScenarioRemoveInstance(tiles.scenario, tiles.instance); // the one at the camera
            tiles.Settle(projection);
            EXPECT_EQ(Access::InstanceCount(cull, tiles.scenario), 600u);
            ExpectWallAt(tiles, kWallDepth);
            for (const Core::Rid instance : instances) {
                cull.ScenarioRemoveInstance(tiles.scenario, instance);
                ids.Free(instance);
            }
        }
    }
}

// A scenario's changes reach the rays one update late: the update after a change builds the next scene while the rays
// still meet the last, the one after meets the new. Moving, disabling, enabling, a new mesh for the occluder, an
// instance removed and placed again before the update (kept), removed (gone), a freed occluder (its instances build
// nothing once the scene is rebuilt), and a new build quality (every scenario rebuilt; the same one, none).
TEST(RaycastOcclusionCull, AScenariosChangesReachTheRaysOneUpdateLater) {
    RaycastOcclusionCull cull{Context{}};
    const Math::IVec2 size(8, 8);
    const Math::Mat4 projection = PerspectiveFor(size);
    OcclusionScene scene(cull, size, Square(-kWallDepth, 100.0f));
    scene.Settle(projection);
    ExpectWallAt(scene, kWallDepth);

    cull.ScenarioSetInstance(scene.scenario, scene.instance, scene.occluder, Translated({0.0f, 0.0f, -10.0f}), true);
    scene.Update(projection);
    ExpectWallAt(scene, 10.0f);
    scene.Update(projection);
    ExpectWallAt(scene, 20.0f);

    cull.ScenarioSetInstance(scene.scenario, scene.instance, scene.occluder, Translated({0.0f, 0.0f, -10.0f}), false);
    scene.Settle(projection);
    ExpectNothingHit(scene, projection);
    cull.ScenarioSetInstance(scene.scenario, scene.instance, scene.occluder, Translated({0.0f, 0.0f, -10.0f}), true);
    scene.Settle(projection);
    ExpectWallAt(scene, 20.0f);

    const Mesh nearer = Square(-5.0f, 100.0f);
    cull.OccluderSetMesh(scene.occluder, nearer.vertices, nearer.indices);
    scene.Settle(projection);
    ExpectWallAt(scene, 15.0f);

    cull.ScenarioRemoveInstance(scene.scenario, scene.instance);
    cull.ScenarioSetInstance(scene.scenario, scene.instance, scene.occluder, Translated({0.0f, 0.0f, -10.0f}), true);
    scene.Settle(projection);
    EXPECT_EQ(Access::InstanceCount(cull, scene.scenario), 1u);
    ExpectWallAt(scene, 15.0f);

    cull.ScenarioRemoveInstance(scene.scenario, scene.instance);
    scene.Settle(projection);
    EXPECT_EQ(Access::InstanceCount(cull, scene.scenario), 0u);
    ExpectNothingHit(scene, projection);

    cull.ScenarioSetInstance(scene.scenario, scene.instance, scene.occluder, kCameraAtRest, true);
    scene.Settle(projection);
    ExpectWallAt(scene, 5.0f);
    cull.SetBuildQuality(RSE::VIEWPORT_OCCLUSION_BUILD_QUALITY_HIGH); // Godot's default: nothing to rebuild
    scene.Update(projection);
    EXPECT_FALSE(Access::CommitStarted(cull, scene.scenario));
    cull.FreeOccluder(scene.occluder);
    EXPECT_FALSE(cull.IsOccluder(scene.occluder));
    scene.Settle(projection);
    ExpectWallAt(scene, 5.0f); // nothing rebuilt the scene
    cull.SetBuildQuality(RSE::VIEWPORT_OCCLUSION_BUILD_QUALITY_LOW);
    scene.Update(projection);
    EXPECT_TRUE(Access::CommitStarted(cull, scene.scenario));
    scene.Update(projection);
    ExpectNothingHit(scene, projection);
}

// What the culling does not know is refused, as Godot's checks do, and leaves it as it was: a scenario or buffer added
// twice, a buffer on a scenario not added, a buffer removed twice; a buffer with no scenario, or a scenario removed,
// is not updated, and a buffer resized to nothing is emptied.
TEST(RaycastOcclusionCull, WhatTheCullingDoesNotKnowIsRefused) {
    RaycastOcclusionCull cull{Context{}};
    const Math::IVec2 size(8, 8);
    const Math::Mat4 projection = PerspectiveFor(size);
    Core::RidOwner<int, false> ids;
    const Core::Rid stranger = ids.MakeRid(0);
    {
        OcclusionScene scene(cull, size, Square(-kWallDepth, 100.0f));
        cull.AddScenario(scene.scenario);
        cull.AddBuffer(scene.buffer);
        cull.BufferSetScenario(scene.buffer, stranger);
        EXPECT_EQ(static_cast<RaycastOcclusionCull::RaycastHZBuffer &>(scene.Buffer()).m_ScenarioRid, scene.scenario);
        EXPECT_EQ(cull.BufferGetPtr(stranger), nullptr);
        EXPECT_FALSE(cull.BufferGetDebugTexture(stranger).IsValid());
        cull.BufferUpdate(stranger, kCameraAtRest, projection, false);
        EXPECT_FALSE(cull.IsOccluder(stranger));

        cull.BufferSetScenario(scene.buffer, Core::Rid());
        scene.Update(projection);
        EXPECT_EQ(scene.Depth(0, 0), FLT_MAX);
        cull.BufferSetScenario(scene.buffer, scene.scenario);
        scene.Settle(projection);
        ExpectWallAt(scene, kWallDepth);

        cull.BufferSetSize(scene.buffer, {0, 0});
        EXPECT_TRUE(scene.Buffer().IsEmpty());
        scene.Update(projection);
        EXPECT_TRUE(scene.Buffer().IsEmpty());
        cull.BufferSetSize(scene.buffer, size);

        cull.RemoveScenario(scene.scenario);
        EXPECT_FALSE(Access::HasScenario(cull, scene.scenario));
        scene.Update(projection);
        EXPECT_EQ(scene.Depth(0, 0), FLT_MAX);
        cull.AddScenario(scene.scenario); // for the scene's own removal
    }
    ids.Free(stranger);
}

#if defined(__linux__)
namespace {

std::size_t ProcessThreads() {
    std::size_t count = 0;
    for ([[maybe_unused]] const std::filesystem::directory_entry &task :
         std::filesystem::directory_iterator("/proc/self/task")) {
        count++;
    }
    return count;
}

} // namespace
#endif

// Embree's device is made with Godot's threads setting but starts no thread: the scenes are built by the pool's
// threads joining the commit (D159), and the device's own threads never start, through builds and rebuilds.
TEST(RaycastOcclusionCull, EmbreeStartsNoThreadOfItsOwn) {
#if !defined(__linux__)
    GTEST_SKIP() << "counts the process's threads in /proc/self/task";
#else
    Core::WorkerPool pool(Core::WorkerPoolSpec{.workers = 4});
    const std::size_t threads = ProcessThreads();
    {
        RaycastOcclusionCull cull(Context{.workerPool = &pool});
        const Math::IVec2 size(8, 8);
        const Math::Mat4 projection = PerspectiveFor(size);
        OcclusionScene scene(cull, size, Grid(-kWallDepth, 100.0f, 40));
        scene.Settle(projection);
        ExpectWallAt(scene, kWallDepth);
        for (int move = 1; move <= 3; move++) {
            cull.ScenarioSetInstance(scene.scenario, scene.instance, scene.occluder,
                                     Translated({0.0f, 0.0f, -static_cast<float>(move)}), true);
            scene.Settle(projection);
            ExpectWallAt(scene, kWallDepth + static_cast<float>(move));
        }
        EXPECT_TRUE(Access::HasDevice(cull));
        EXPECT_EQ(ProcessThreads(), threads);
    }
    EXPECT_EQ(ProcessThreads(), threads);
#endif
}
