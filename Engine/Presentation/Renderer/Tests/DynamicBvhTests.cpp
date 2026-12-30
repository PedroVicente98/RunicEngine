// REN-6 checkpoint 2, step 1: Godot's DynamicBVH (core/math/dynamic_bvh) in Runic types. Godot has no test of it: these
// check that its box, convex and ray queries find what a search of every leaf with the same tests finds, through
// inserts, updates, removals, the three optimizations and a tree deep enough to outgrow the query stack, and the parts
// of its behavior the scene cull relies on.
#include "Scene/DynamicBvh.hpp"
#include "Scene/SceneMath.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <random>
#include <set>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer::Detail;

namespace {

struct Item {
    int id = 0;
    Math::AABB box;
    DynamicBvh::Id handle;
    bool present = false;
};

// Godot's leaf tests (DynamicBVH::Volume), written apart from the tree.
struct Bounds {
    Math::Vec3 min, max;
};

Bounds BoundsOf(const Math::AABB &box) { return {box.position, box.position + box.size}; }

bool Touch(const Bounds &a, const Bounds &b) {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y && a.min.z <= b.max.z &&
           a.max.z >= b.min.z;
}

bool MeetsConvex(const Bounds &v, const std::vector<Math::Plane> &planes, const std::vector<Math::Vec3> &points) {
    Bounds hull{points[0], points[0]};
    for (const Math::Vec3 &point : points) {
        hull.min = Math::Min(hull.min, point);
        hull.max = Math::Max(hull.max, point);
    }
    if (!Touch(v, hull)) {
        return false;
    }
    const Math::Vec3 half = (v.max - v.min) * 0.5f;
    const Math::Vec3 ofs = v.min + half;
    for (const Math::Plane &p : planes) {
        Math::Vec3 point((p.normal.x > 0) ? -half.x : half.x, (p.normal.y > 0) ? -half.y : half.y,
                         (p.normal.z > 0) ? -half.z : half.z);
        point += ofs;
        if (Math::Dot(p.normal, point) > p.d) {
            return false;
        }
    }
    for (int k = 0; k < 3; k++) {
        int above = 0;
        int below = 0;
        for (const Math::Vec3 &point : points) {
            above += point[k] > ofs[k] + half[k] ? 1 : 0;
            below += point[k] < ofs[k] - half[k] ? 1 : 0;
        }
        if (above == static_cast<int>(points.size()) || below == static_cast<int>(points.size())) {
            return false;
        }
    }
    return true;
}

bool MeetsRay(const Bounds &v, const Math::Vec3 &from, const Math::Vec3 &to) {
    const Math::Vec3 dir = Normalized(to - from);
    Math::Vec3 inv(0.0f);
    for (int i = 0; i < 3; ++i) {
        inv[i] = dir[i] == 0.0f ? 1e20f : 1.0f / dir[i];
    }
    const unsigned sign[3] = {inv[0] < 0.0f, inv[1] < 0.0f, inv[2] < 0.0f};
    const Math::Vec3 bounds[2] = {v.min, v.max};
    const float lambdaMax = Math::Dot(dir, to - from);
    float tmin = (bounds[sign[0]].x - from.x) * inv.x;
    float tmax = (bounds[1 - sign[0]].x - from.x) * inv.x;
    const float tymin = (bounds[sign[1]].y - from.y) * inv.y;
    const float tymax = (bounds[1 - sign[1]].y - from.y) * inv.y;
    if ((tmin > tymax) || (tymin > tmax)) {
        return false;
    }
    tmin = std::max(tmin, tymin);
    tmax = std::min(tmax, tymax);
    const float tzmin = (bounds[sign[2]].z - from.z) * inv.z;
    const float tzmax = (bounds[1 - sign[2]].z - from.z) * inv.z;
    if ((tmin > tzmax) || (tzmin > tmax)) {
        return false;
    }
    tmin = std::max(tmin, tzmin);
    tmax = std::min(tmax, tzmax);
    return tmin < lambdaMax && tmax > 0.0f;
}

struct Collect {
    std::vector<int> *ids = nullptr;
    bool operator()(void *data) {
        ids->push_back(static_cast<Item *>(data)->id);
        return false;
    }
};

struct StopAtFirst {
    int found = 0;
    bool operator()(void *) {
        ++found;
        return true;
    }
};

std::set<int> Sorted(const std::vector<int> &ids) { return {ids.begin(), ids.end()}; }

class Scene {
  public:
    explicit Scene(std::uint32_t seed) : m_Random(seed) {}

    Math::AABB RandomBox() {
        std::uniform_real_distribution<float> position(-100.0f, 100.0f);
        std::uniform_real_distribution<float> size(0.0f, 8.0f);
        return {{position(m_Random), position(m_Random), position(m_Random)},
                {size(m_Random), size(m_Random), size(m_Random)}};
    }

    void Insert(int count) {
        for (int i = 0; i < count; ++i) {
            Item &item = m_Items.emplace_back();
            item.id = static_cast<int>(m_Items.size()) - 1;
            item.box = RandomBox();
            item.handle = m_Bvh.Insert(item.box, &item);
            item.present = true;
        }
    }

    // Moves every third item and removes every fifth.
    void MoveAndRemove() {
        for (Item &item : m_Items) {
            if (!item.present) {
                continue;
            }
            if (item.id % 5 == 0) {
                m_Bvh.Remove(item.handle);
                item.present = false;
            } else if (item.id % 3 == 0) {
                item.box = RandomBox();
                EXPECT_TRUE(m_Bvh.Update(item.handle, item.box));
            }
        }
    }

    // Every query of the tree against a search of every present leaf.
    void ExpectQueriesMatchASearch() {
        for (int q = 0; q < 20; ++q) {
            const Math::AABB box = RandomBox();
            const Math::AABB query{box.position, box.size * 4.0f};
            std::vector<int> found;
            Collect collect{&found};
            m_Bvh.AabbQuery(query, collect);
            EXPECT_EQ(found.size(), Sorted(found).size()) << "a leaf found twice";
            EXPECT_EQ(Sorted(found), Search([&](const Bounds &b) { return Touch(b, BoundsOf(query)); }));
        }
        const std::array<Math::Mat4, 3> cameras = {
            Math::Mat4(1.0f),
            TransformOf(BasisLookingAt({1.0f, -0.2f, 0.4f}, {0, 1, 0}), {-20.0f, 5.0f, 10.0f}),
            TransformOf(BasisLookingAt({-0.3f, 0.1f, -1.0f}, {0, 1, 0}), {30.0f, -10.0f, 60.0f}),
        };
        for (const Math::Mat4 &camera : cameras) {
            const std::array<Math::Plane, kProjectionPlaneCount> frustum =
                ProjectionPlanes(Perspective(60.0f, 1.5f, 0.5f, 120.0f), camera);
            const std::vector<Math::Plane> planes(frustum.begin(), frustum.end());
            const std::vector<Math::Vec3> points =
                ComputeConvexMeshPoints(planes.data(), static_cast<int>(planes.size()));
            ASSERT_EQ(points.size(), 8u);
            std::vector<int> found;
            Collect collect{&found};
            m_Bvh.ConvexQuery(planes.data(), static_cast<int>(planes.size()), points.data(),
                              static_cast<int>(points.size()), collect);
            EXPECT_EQ(Sorted(found), Search([&](const Bounds &b) { return MeetsConvex(b, planes, points); }));
        }
        for (int q = 0; q < 20; ++q) {
            const Math::Vec3 from = RandomBox().position;
            const Math::Vec3 to = RandomBox().position;
            std::vector<int> found;
            Collect collect{&found};
            m_Bvh.RayQuery(from, to, collect);
            EXPECT_EQ(Sorted(found), Search([&](const Bounds &b) { return MeetsRay(b, from, to); }));
        }
    }

    template <typename Test> std::set<int> Search(const Test &test) const {
        std::set<int> ids;
        for (const Item &item : m_Items) {
            if (item.present && test(BoundsOf(item.box))) {
                ids.insert(item.id);
            }
        }
        return ids;
    }

    int PresentCount() const {
        return static_cast<int>(std::count_if(m_Items.begin(), m_Items.end(), [](const Item &i) { return i.present; }));
    }

    DynamicBvh &Bvh() { return m_Bvh; }

  private:
    std::mt19937 m_Random;
    std::deque<Item> m_Items; // stable addresses: the tree keeps pointers to them
    DynamicBvh m_Bvh;
};

} // namespace

TEST(DynamicBvh, QueriesFindWhatASearchOfEveryLeafFinds) {
    Scene scene(20261230);
    scene.Insert(2000);
    EXPECT_EQ(scene.Bvh().GetLeafCount(), 2000);
    scene.ExpectQueriesMatchASearch();

    scene.MoveAndRemove();
    EXPECT_EQ(scene.Bvh().GetLeafCount(), scene.PresentCount());
    scene.ExpectQueriesMatchASearch();
}

TEST(DynamicBvh, TheOptimizationsKeepEveryLeaf) {
    Scene scene(7);
    scene.Insert(700);
    scene.MoveAndRemove();
    const int present = scene.PresentCount();

    scene.Bvh().OptimizeIncremental(1);
    scene.Bvh().OptimizeIncremental(-1); // a pass per leaf
    scene.ExpectQueriesMatchASearch();

    scene.Bvh().OptimizeTopDown();
    std::vector<DynamicBvh::Id> elements;
    scene.Bvh().GetElements(&elements);
    EXPECT_EQ(static_cast<int>(elements.size()), present);
    scene.ExpectQueriesMatchASearch();

    scene.Bvh().OptimizeBottomUp();
    elements.clear();
    scene.Bvh().GetElements(&elements);
    EXPECT_EQ(static_cast<int>(elements.size()), present);
    scene.ExpectQueriesMatchASearch();
    EXPECT_EQ(scene.Bvh().GetLeafCount(), present);
}

TEST(DynamicBvh, ATreeDeeperThanTheQueryStackIsStillSearchedWhole) {
    // Boxes in a row, each inserted further along: each new leaf pairs with the last, so the tree is a chain.
    constexpr int kCount = 400;
    std::vector<int> ids(kCount);
    DynamicBvh bvh;
    for (int i = 0; i < kCount; ++i) {
        ids[i] = i;
        bvh.Insert({{static_cast<float>(i) * 2.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}}, &ids[i]);
    }
    EXPECT_GT(bvh.GetMaxDepth(), 2 * 128);

    std::vector<int> found;
    const auto collect = [&found](void *data) {
        found.push_back(*static_cast<int *>(data));
        return false;
    };
    auto collector = collect;
    bvh.AabbQuery({{-1.0f, -1.0f, -1.0f}, {1000.0f, 3.0f, 3.0f}}, collector);
    EXPECT_EQ(Sorted(found).size(), static_cast<std::size_t>(kCount));

    found.clear();
    const std::array<Math::Plane, 6> box = {Math::Plane{{1, 0, 0}, 1000}, Math::Plane{{-1, 0, 0}, 10},
                                            Math::Plane{{0, 1, 0}, 10},   Math::Plane{{0, -1, 0}, 10},
                                            Math::Plane{{0, 0, 1}, 10},   Math::Plane{{0, 0, -1}, 10}};
    const std::vector<Math::Vec3> points = ComputeConvexMeshPoints(box.data(), static_cast<int>(box.size()));
    bvh.ConvexQuery(box.data(), static_cast<int>(box.size()), points.data(), static_cast<int>(points.size()),
                    collector);
    EXPECT_EQ(Sorted(found).size(), static_cast<std::size_t>(kCount));

    found.clear();
    bvh.RayQuery({-5.0f, 0.5f, 0.5f}, {1000.0f, 0.5f, 0.5f}, collector);
    EXPECT_EQ(Sorted(found).size(), static_cast<std::size_t>(kCount));

    bvh.OptimizeIncremental(-1);
    bvh.OptimizeTopDown();
    EXPECT_LT(bvh.GetMaxDepth(), 2 * 128);
}

TEST(DynamicBvh, AQueryStopsWhenItsResultSaysSoAndAnUnmovedBoxIsNoUpdate) {
    Scene scene(3);
    scene.Insert(50);
    StopAtFirst stop;
    scene.Bvh().AabbQuery({{-200, -200, -200}, {400, 400, 400}}, stop);
    EXPECT_EQ(stop.found, 1);

    DynamicBvh bvh;
    int data = 0;
    const DynamicBvh::Id id = bvh.Insert({{1, 2, 3}, {1, 1, 1}}, &data);
    EXPECT_TRUE(id.IsValid());
    EXPECT_FALSE(bvh.Update(id, {{1.000001f, 2, 3}, {1, 1, 1}})); // within Godot's is_equal_approx
    EXPECT_TRUE(bvh.Update(id, {{1.5f, 2, 3}, {1, 1, 1}}));
    EXPECT_FALSE(bvh.Update(DynamicBvh::Id(), {{0, 0, 0}, {1, 1, 1}})); // an invalid id: Godot's error
}

TEST(DynamicBvh, ClearEmptiesTheTreeButKeepsGodotsLeafCountAndTheIndexIsSetOnlyEmpty) {
    DynamicBvh bvh;
    bvh.SetIndex(7);
    EXPECT_EQ(bvh.GetIndex(), 7u);
    std::array<int, 3> data{};
    for (int &each : data) {
        bvh.Insert({{0, 0, 0}, {1, 1, 1}}, &each);
    }
    bvh.SetIndex(9); // refused: the tree holds leaves
    EXPECT_EQ(bvh.GetIndex(), 7u);
    EXPECT_EQ(bvh.GetMaxDepth(), 3);

    bvh.Clear();
    EXPECT_TRUE(bvh.IsEmpty());
    EXPECT_EQ(bvh.GetMaxDepth(), 0);
    EXPECT_EQ(bvh.GetLeafCount(), 3); // Godot's clear leaves total_leaves as it was (P98)
}
