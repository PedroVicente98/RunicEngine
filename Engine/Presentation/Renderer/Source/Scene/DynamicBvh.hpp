/**************************************************************************/
/*  dynamic_bvh.h                                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/dynamic_bvh.h; rewritten in Runic types.
#pragma once

// Godot's DynamicBVH: the dynamic tree of boxes the scene cull keeps its instances in (a pair per cell, geometry and
// volumes: RunicDocs › Godot-derived code › Culling per cell) and queries by box, by convex shape and by ray. Godot's
// Vector3, AABB and Plane are Math's, its real_t a float, its LocalVector and List std::vectors, its PagedAllocator
// Core's; the query stack Godot takes with alloca is a std::array of the same size on the stack. Bullet's notice below
// stays with the code, as its licence asks. Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Math.hpp"
#include "PagedAllocator.hpp"
#include "Plane.hpp"

#include "Device/ErrorChecks.hpp"
#include "Scene/SceneMath.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

// clang-format off: Bullet's notice stays as Godot has it ("This notice may not be removed or altered").
// Based on bullet Dbvh

/*
Bullet Continuous Collision Detection and Physics Library
Copyright (c) 2003-2013 Erwin Coumans  http://bulletphysics.org

This software is provided 'as-is', without any express or implied warranty.
In no event will the authors be held liable for any damages arising from the use of this software.
Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it freely,
subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not claim that you wrote the original software. If you use this software in a product, an acknowledgment in the product documentation would be appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
*/

///DynamicBVH implementation by Nathanael Presson
// clang-format on
// The DynamicBVH class implements a fast dynamic bounding volume tree based on axis aligned bounding boxes (aabb tree).

namespace Runic::Renderer::Detail {

class DynamicBvh {
    struct Node;

    static constexpr std::string_view kErrorArea = "dynamic bvh";
    static constexpr int kAxisCount = 3;
    static constexpr int kChildCount = 2;
    // The tiebreaker's linear congruential step when two children are as close.
    static constexpr std::uint32_t kTiebreakerMultiplier = 1664525U;
    static constexpr std::uint32_t kTiebreakerModulus = 48271U;
    // The inverse of a ray's direction along an axis it does not move on (Bullet's B3_LARGE_FLOAT).
    static constexpr float kLargeInverseDirection = 1e20f;

  public:
    // A leaf's lookahead of -1 reinserts it from the root.
    static constexpr int kLookaheadFromRoot = -1;
    static constexpr int kDefaultBottomUpThreshold = 128;
    // FetchLeaves' depth that takes every leaf.
    static constexpr int kFetchAllDepths = -1;

    struct Id {
        Node *node = nullptr;

      public:
        bool IsValid() const { return node != nullptr; }
    };

  private:
    struct Volume {
        Math::Vec3 min{0.0f}, max{0.0f};

        Math::Vec3 GetCenter() const { return ((min + max) / 2.0f); }
        Math::Vec3 GetLength() const { return (max - min); }

        bool Contains(const Volume &a) const {
            return ((min.x <= a.min.x) && (min.y <= a.min.y) && (min.z <= a.min.z) && (max.x >= a.max.x) &&
                    (max.y >= a.max.y) && (max.z >= a.max.z));
        }

        Volume Merge(const Volume &b) const {
            Volume r;
            for (int i = 0; i < kAxisCount; ++i) {
                if (min[i] < b.min[i]) {
                    r.min[i] = min[i];
                } else {
                    r.min[i] = b.min[i];
                }
                if (max[i] > b.max[i]) {
                    r.max[i] = max[i];
                } else {
                    r.max[i] = b.max[i];
                }
            }
            return r;
        }

        float GetSize() const {
            const Math::Vec3 edges = GetLength();
            return (edges.x * edges.y * edges.z + edges.x + edges.y + edges.z);
        }

        bool IsNotEqualTo(const Volume &b) const {
            return ((min.x != b.min.x) || (min.y != b.min.y) || (min.z != b.min.z) || (max.x != b.max.x) ||
                    (max.y != b.max.y) || (max.z != b.max.z));
        }

        float GetProximityTo(const Volume &b) const {
            const Math::Vec3 d = (min + max) - (b.min + b.max);
            return (std::abs(d.x) + std::abs(d.y) + std::abs(d.z));
        }

        int SelectByProximity(const Volume &a, const Volume &b, std::uint32_t &tiebreaker) const {
            const float proxA = GetProximityTo(a);
            const float proxB = GetProximityTo(b);
            if (proxA == proxB) {
                tiebreaker *= kTiebreakerMultiplier;
                return (tiebreaker % kTiebreakerModulus) & 1;
            }
            return proxA < proxB ? 0 : 1;
        }

        //
        bool Intersects(const Volume &b) const {
            return ((min.x <= b.max.x) && (max.x >= b.min.x) && (min.y <= b.max.y) && (max.y >= b.min.y) &&
                    (min.z <= b.max.z) && (max.z >= b.min.z));
        }

        bool IntersectsConvex(const Math::Plane *planes, int planeCount, const Math::Vec3 *points,
                              int pointCount) const {
            const Math::Vec3 halfExtents = (max - min) * 0.5f;
            const Math::Vec3 ofs = min + halfExtents;

            for (int i = 0; i < planeCount; i++) {
                const Math::Plane &p = planes[i];
                Math::Vec3 point((p.normal.x > 0) ? -halfExtents.x : halfExtents.x,
                                 (p.normal.y > 0) ? -halfExtents.y : halfExtents.y,
                                 (p.normal.z > 0) ? -halfExtents.z : halfExtents.z);
                point += ofs;
                if (Math::Dot(p.normal, point) > p.d) { // Plane::is_point_over
                    return false;
                }
            }

            // Make sure all points in the shape aren't fully separated from the AABB on
            // each axis.
            int badPointCountsPositive[kAxisCount] = {0};
            int badPointCountsNegative[kAxisCount] = {0};

            for (int k = 0; k < kAxisCount; k++) {
                for (int i = 0; i < pointCount; i++) {
                    if (points[i][k] > ofs[k] + halfExtents[k]) {
                        badPointCountsPositive[k]++;
                    }
                    if (points[i][k] < ofs[k] - halfExtents[k]) {
                        badPointCountsNegative[k]++;
                    }
                }

                if (badPointCountsNegative[k] == pointCount) {
                    return false;
                }
                if (badPointCountsPositive[k] == pointCount) {
                    return false;
                }
            }

            return true;
        }
    };

    struct Node {
        Volume volume;
        Node *parent = nullptr;
        union {
            Node *children[kChildCount];
            void *data;
        };

        bool IsLeaf() const { return children[1] == nullptr; }
        bool IsInternal() const { return (!IsLeaf()); }

        int GetIndexInParent() const {
            RUNIC_ERR_FAIL_NULL_V(parent, 0);
            return (parent->children[1] == this) ? 1 : 0;
        }
        void GetMaxDepth(int depth, int &rMaxDepth) {
            if (IsInternal()) {
                children[0]->GetMaxDepth(depth + 1, rMaxDepth);
                children[1]->GetMaxDepth(depth + 1, rMaxDepth);
            } else {
                rMaxDepth = std::max(rMaxDepth, depth);
            }
        }

        //
        int CountLeaves() const {
            if (IsInternal()) {
                return children[0]->CountLeaves() + children[1]->CountLeaves();
            } else {
                return (1);
            }
        }

        bool IsLeftOfAxis(const Math::Vec3 &org, const Math::Vec3 &axis) const {
            return Math::Dot(axis, volume.GetCenter() - org) <= 0;
        }

        Node() {
            children[0] = nullptr;
            children[1] = nullptr;
        }
    };

    Core::PagedAllocator<Node> m_NodeAllocator;
    // Fields
    Node *m_BvhRoot = nullptr;
    int m_Lookahead = kLookaheadFromRoot;
    int m_TotalLeaves = 0;
    std::uint32_t m_OptimizePath = 0;
    std::uint32_t m_Index = 0;
    std::uint32_t m_Tiebreaker = 134775813U;

    static constexpr int kAllocaStackSize = 128;

    void DeleteNode(Node *node);
    void RecurseDeleteNode(Node *node);
    Node *CreateNode(Node *parent, void *data);
    Node *CreateNodeWithVolume(Node *parent, const Volume &volume, void *data);
    void InsertLeaf(Node *root, Node *leaf);
    Node *RemoveLeaf(Node *rLeaf);
    void FetchLeaves(Node *root, std::vector<Node *> &rLeaves, int depth = kFetchAllDepths);
    static int Split(Node **rLeaves, int count, const Math::Vec3 &org, const Math::Vec3 &axis);
    static Volume Bounds(Node **rLeaves, int count);
    void BottomUp(Node **rLeaves, int count);
    Node *TopDown(Node **rLeaves, int count, int buThreshold);
    Node *NodeSort(Node *rNode, Node *&rRoot);

    void UpdateLeaf(Node *rLeaf, int lookahead = kLookaheadFromRoot); // Godot's _update

    void ExtractLeaves(Node *node, std::vector<Id> *rElements);

    bool RayAabb(const Math::Vec3 &rayFrom, const Math::Vec3 &rayInvDirection, const unsigned int raySign[kAxisCount],
                 const Math::Vec3 bounds[kChildCount], float &rTmin, float lambdaMin, float lambdaMax) {
        float tmax, tymin, tymax, tzmin, tzmax;
        rTmin = (bounds[raySign[0]].x - rayFrom.x) * rayInvDirection.x;
        tmax = (bounds[1 - raySign[0]].x - rayFrom.x) * rayInvDirection.x;
        tymin = (bounds[raySign[1]].y - rayFrom.y) * rayInvDirection.y;
        tymax = (bounds[1 - raySign[1]].y - rayFrom.y) * rayInvDirection.y;

        if ((rTmin > tymax) || (tymin > tmax)) {
            return false;
        }

        if (tymin > rTmin) {
            rTmin = tymin;
        }

        if (tymax < tmax) {
            tmax = tymax;
        }

        tzmin = (bounds[raySign[2]].z - rayFrom.z) * rayInvDirection.z;
        tzmax = (bounds[1 - raySign[2]].z - rayFrom.z) * rayInvDirection.z;

        if ((rTmin > tzmax) || (tzmin > tmax)) {
            return false;
        }
        if (tzmin > rTmin) {
            rTmin = tzmin;
        }
        if (tzmax < tmax) {
            tmax = tzmax;
        }
        return ((rTmin < lambdaMax) && (tmax > lambdaMin));
    }

  public:
    DynamicBvh() = default;
    DynamicBvh(const DynamicBvh &) = delete;
    DynamicBvh &operator=(const DynamicBvh &) = delete;

    // Methods
    void Clear();
    bool IsEmpty() const { return (nullptr == m_BvhRoot); }
    void OptimizeBottomUp();
    void OptimizeTopDown(int buThreshold = kDefaultBottomUpThreshold);
    void OptimizeIncremental(int passes);
    Id Insert(const Math::AABB &box, void *userdata);
    bool Update(const Id &id, const Math::AABB &box);
    void Remove(const Id &id);
    void GetElements(std::vector<Id> *rElements);

    int GetLeafCount() const;
    int GetMaxDepth() const;

    /* Discouraged, but works as a reference on how it must be used */
    struct DefaultQueryResult {
        virtual bool operator()(void *data) = 0; // return true whether you want to continue the query
        virtual ~DefaultQueryResult() {}
    };

    template <typename QueryResult> void AabbQuery(const Math::AABB &aabb, QueryResult &rResult);
    template <typename QueryResult>
    void ConvexQuery(const Math::Plane *planes, int planeCount, const Math::Vec3 *points, int pointCount,
                     QueryResult &rResult);
    template <typename QueryResult> void RayQuery(const Math::Vec3 &from, const Math::Vec3 &to, QueryResult &rResult);

    void SetIndex(std::uint32_t index);
    std::uint32_t GetIndex() const;

    ~DynamicBvh();
};

template <typename QueryResult> void DynamicBvh::AabbQuery(const Math::AABB &box, QueryResult &rResult) {
    if (!m_BvhRoot) {
        return;
    }

    Volume volume;
    volume.min = box.position;
    volume.max = box.position + box.size;

    std::array<const Node *, kAllocaStackSize> allocaStack{};
    const Node **stack = allocaStack.data();
    stack[0] = m_BvhRoot;
    std::int32_t depth = 1;
    std::int32_t threshold = kAllocaStackSize - 2;

    std::vector<const Node *> auxStack; // only used in rare occasions when you run out of alloca memory because tree is
                                        // too unbalanced. Should correct itself over time.

    do {
        depth--;
        const Node *n = stack[depth];
        if (n->volume.Intersects(volume)) {
            if (n->IsInternal()) {
                if (depth > threshold) {
                    if (auxStack.empty()) {
                        auxStack.resize(kAllocaStackSize * 2);
                        std::copy(allocaStack.begin(), allocaStack.end(), auxStack.begin());
                    } else {
                        auxStack.resize(auxStack.size() * 2);
                    }
                    stack = auxStack.data();
                    threshold = static_cast<std::int32_t>(auxStack.size()) - 2;
                }
                stack[depth++] = n->children[0];
                stack[depth++] = n->children[1];
            } else {
                if (rResult(n->data)) {
                    return;
                }
            }
        }
    } while (depth > 0);
}

template <typename QueryResult>
void DynamicBvh::ConvexQuery(const Math::Plane *planes, int planeCount, const Math::Vec3 *points, int pointCount,
                             QueryResult &rResult) {
    if (!m_BvhRoot) {
        return;
    }

    // generate a volume anyway to improve pre-testing
    Volume volume;
    for (int i = 0; i < pointCount; i++) {
        if (i == 0) {
            volume.min = points[0];
            volume.max = points[0];
        } else {
            volume.min = Math::Min(volume.min, points[i]);
            volume.max = Math::Max(volume.max, points[i]);
        }
    }

    std::array<const Node *, kAllocaStackSize> allocaStack{};
    const Node **stack = allocaStack.data();
    stack[0] = m_BvhRoot;
    std::int32_t depth = 1;
    std::int32_t threshold = kAllocaStackSize - 2;

    std::vector<const Node *> auxStack; // only used in rare occasions when you run out of alloca memory because tree is
                                        // too unbalanced. Should correct itself over time.

    do {
        depth--;
        const Node *n = stack[depth];
        if (n->volume.Intersects(volume) && n->volume.IntersectsConvex(planes, planeCount, points, pointCount)) {
            if (n->IsInternal()) {
                if (depth > threshold) {
                    if (auxStack.empty()) {
                        auxStack.resize(kAllocaStackSize * 2);
                        std::copy(allocaStack.begin(), allocaStack.end(), auxStack.begin());
                    } else {
                        auxStack.resize(auxStack.size() * 2);
                    }
                    stack = auxStack.data();
                    threshold = static_cast<std::int32_t>(auxStack.size()) - 2;
                }
                stack[depth++] = n->children[0];
                stack[depth++] = n->children[1];
            } else {
                if (rResult(n->data)) {
                    return;
                }
            }
        }
    } while (depth > 0);
}

template <typename QueryResult>
void DynamicBvh::RayQuery(const Math::Vec3 &from, const Math::Vec3 &to, QueryResult &rResult) {
    if (!m_BvhRoot) {
        return;
    }

    Math::Vec3 rayDir = (to - from);
    rayDir = Normalized(rayDir);

    /// what about division by zero? --> just set rayDirection[i] to INF/B3_LARGE_FLOAT
    Math::Vec3 invDir(0.0f);
    invDir[0] = rayDir[0] == 0.0f ? kLargeInverseDirection : 1.0f / rayDir[0];
    invDir[1] = rayDir[1] == 0.0f ? kLargeInverseDirection : 1.0f / rayDir[1];
    invDir[2] = rayDir[2] == 0.0f ? kLargeInverseDirection : 1.0f / rayDir[2];
    const unsigned int signs[kAxisCount] = {invDir[0] < 0.0f, invDir[1] < 0.0f, invDir[2] < 0.0f};

    const float lambdaMax = Math::Dot(rayDir, to - from);

    Math::Vec3 bounds[kChildCount];

    std::array<const Node *, kAllocaStackSize> allocaStack{};
    const Node **stack = allocaStack.data();
    stack[0] = m_BvhRoot;
    std::int32_t depth = 1;
    std::int32_t threshold = kAllocaStackSize - 2;

    std::vector<const Node *> auxStack; // only used in rare occasions when you run out of alloca memory because tree is
                                        // too unbalanced. Should correct itself over time.

    do {
        depth--;
        const Node *node = stack[depth];
        bounds[0] = node->volume.min;
        bounds[1] = node->volume.max;
        float tmin = 1.f, lambdaMin = 0.f;
        unsigned int result1 = false;
        result1 = RayAabb(from, invDir, signs, bounds, tmin, lambdaMin, lambdaMax);
        if (result1) {
            if (node->IsInternal()) {
                if (depth > threshold) {
                    if (auxStack.empty()) {
                        auxStack.resize(kAllocaStackSize * 2);
                        std::copy(allocaStack.begin(), allocaStack.end(), auxStack.begin());
                    } else {
                        auxStack.resize(auxStack.size() * 2);
                    }
                    stack = auxStack.data();
                    threshold = static_cast<std::int32_t>(auxStack.size()) - 2;
                }
                stack[depth++] = node->children[0];
                stack[depth++] = node->children[1];
            } else {
                if (rResult(node->data)) {
                    return;
                }
            }
        }
    } while (depth > 0);
}

} // namespace Runic::Renderer::Detail
