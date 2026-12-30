/**************************************************************************/
/*  dynamic_bvh.cpp                                                       */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/dynamic_bvh.cpp; rewritten in Runic types.

#include "Scene/DynamicBvh.hpp"

#include <climits>
#include <limits>
#include <utility>

namespace Runic::Renderer::Detail {

void DynamicBvh::DeleteNode(Node *node) { m_NodeAllocator.Free(node); }

void DynamicBvh::RecurseDeleteNode(Node *node) {
    if (!node->IsLeaf()) {
        RecurseDeleteNode(node->children[0]);
        RecurseDeleteNode(node->children[1]);
    }
    if (node == m_BvhRoot) {
        m_BvhRoot = nullptr;
    }
    DeleteNode(node);
}

DynamicBvh::Node *DynamicBvh::CreateNode(Node *parent, void *data) {
    Node *node = m_NodeAllocator.Allocate();
    node->parent = parent;
    node->data = data;
    return (node);
}

DynamicBvh::Node *DynamicBvh::CreateNodeWithVolume(Node *parent, const Volume &volume, void *data) {
    Node *node = CreateNode(parent, data);
    node->volume = volume;
    return node;
}

void DynamicBvh::InsertLeaf(Node *root, Node *leaf) {
    if (!m_BvhRoot) {
        m_BvhRoot = leaf;
        leaf->parent = nullptr;
    } else {
        if (!root->IsLeaf()) {
            do {
                root = root->children[leaf->volume.SelectByProximity(root->children[0]->volume,
                                                                     root->children[1]->volume, m_Tiebreaker)];
            } while (!root->IsLeaf());
        }
        Node *prev = root->parent;
        Node *node = CreateNodeWithVolume(prev, leaf->volume.Merge(root->volume), nullptr);
        if (prev) {
            prev->children[root->GetIndexInParent()] = node;
            node->children[0] = root;
            root->parent = node;
            node->children[1] = leaf;
            leaf->parent = node;
            do {
                if (!prev->volume.Contains(node->volume)) {
                    prev->volume = prev->children[0]->volume.Merge(prev->children[1]->volume);
                } else {
                    break;
                }
                node = prev;
            } while (nullptr != (prev = node->parent));
        } else {
            node->children[0] = root;
            root->parent = node;
            node->children[1] = leaf;
            leaf->parent = node;
            m_BvhRoot = node;
        }
    }
}

DynamicBvh::Node *DynamicBvh::RemoveLeaf(Node *rLeaf) {
    if (rLeaf == m_BvhRoot) {
        m_BvhRoot = nullptr;
        return (nullptr);
    } else {
        Node *parent = rLeaf->parent;
        Node *prev = parent->parent;
        Node *sibling = parent->children[1 - rLeaf->GetIndexInParent()];
        if (prev) {
            prev->children[parent->GetIndexInParent()] = sibling;
            sibling->parent = prev;
            DeleteNode(parent);
            while (prev) {
                const Volume pb = prev->volume;
                prev->volume = prev->children[0]->volume.Merge(prev->children[1]->volume);
                if (pb.IsNotEqualTo(prev->volume)) {
                    prev = prev->parent;
                } else {
                    break;
                }
            }
            return (prev ? prev : m_BvhRoot);
        } else {
            m_BvhRoot = sibling;
            sibling->parent = nullptr;
            DeleteNode(parent);
            return (m_BvhRoot);
        }
    }
}

void DynamicBvh::FetchLeaves(Node *root, std::vector<Node *> &rLeaves, int depth) {
    if (root->IsInternal() && depth) {
        FetchLeaves(root->children[0], rLeaves, depth - 1);
        FetchLeaves(root->children[1], rLeaves, depth - 1);
        DeleteNode(root);
    } else {
        rLeaves.push_back(root);
    }
}

// Partitions leaves such that leaves[0, n) are on the
// left of axis, and leaves[n, count) are on the right
// of axis. returns N.
int DynamicBvh::Split(Node **rLeaves, int count, const Math::Vec3 &org, const Math::Vec3 &axis) {
    int begin = 0;
    int end = count;
    for (;;) {
        while (begin != end && rLeaves[begin]->IsLeftOfAxis(org, axis)) {
            ++begin;
        }

        if (begin == end) {
            break;
        }

        while (begin != end && !rLeaves[end - 1]->IsLeftOfAxis(org, axis)) {
            --end;
        }

        if (begin == end) {
            break;
        }

        // swap out of place nodes
        --end;
        Node *temp = rLeaves[begin];
        rLeaves[begin] = rLeaves[end];
        rLeaves[end] = temp;
        ++begin;
    }

    return begin;
}

DynamicBvh::Volume DynamicBvh::Bounds(Node **rLeaves, int count) {
    Volume volume = rLeaves[0]->volume;
    for (int i = 1, ni = count; i < ni; ++i) {
        volume = volume.Merge(rLeaves[i]->volume);
    }
    return (volume);
}

void DynamicBvh::BottomUp(Node **rLeaves, int count) {
    constexpr int kNoLeaf = -1;
    while (count > 1) {
        float minsize = std::numeric_limits<float>::infinity();
        int minidx[kChildCount] = {kNoLeaf, kNoLeaf};
        for (int i = 0; i < count; ++i) {
            for (int j = i + 1; j < count; ++j) {
                const float sz = rLeaves[i]->volume.Merge(rLeaves[j]->volume).GetSize();
                if (sz < minsize) {
                    minsize = sz;
                    minidx[0] = i;
                    minidx[1] = j;
                }
            }
        }
        Node *n[] = {rLeaves[minidx[0]], rLeaves[minidx[1]]};
        Node *p = CreateNodeWithVolume(nullptr, n[0]->volume.Merge(n[1]->volume), nullptr);
        p->children[0] = n[0];
        p->children[1] = n[1];
        n[0]->parent = p;
        n[1]->parent = p;
        rLeaves[minidx[0]] = p;
        rLeaves[minidx[1]] = rLeaves[count - 1];
        --count;
    }
}

DynamicBvh::Node *DynamicBvh::TopDown(Node **rLeaves, int count, int buThreshold) {
    static const Math::Vec3 kAxis[kAxisCount] = {Math::kUnitX, Math::kUnitY, Math::kUnitZ};

    constexpr int kNoAxis = -1;
    RUNIC_ERR_FAIL_COND_V(buThreshold <= 1, nullptr);
    if (count > 1) {
        if (count > buThreshold) {
            const Volume vol = Bounds(rLeaves, count);
            const Math::Vec3 org = vol.GetCenter();
            int partition;
            int bestaxis = kNoAxis;
            int bestmidp = count;
            int splitcount[kAxisCount][kChildCount] = {{0, 0}, {0, 0}, {0, 0}};
            int i;
            for (i = 0; i < count; ++i) {
                const Math::Vec3 x = rLeaves[i]->volume.GetCenter() - org;
                for (int j = 0; j < kAxisCount; ++j) {
                    ++splitcount[j][Math::Dot(x, kAxis[j]) > 0 ? 1 : 0];
                }
            }
            for (i = 0; i < kAxisCount; ++i) {
                if ((splitcount[i][0] > 0) && (splitcount[i][1] > 0)) {
                    const int midp =
                        static_cast<int>(std::abs(static_cast<float>(splitcount[i][0] - splitcount[i][1])));
                    if (midp < bestmidp) {
                        bestaxis = i;
                        bestmidp = midp;
                    }
                }
            }
            if (bestaxis >= 0) {
                partition = Split(rLeaves, count, org, kAxis[bestaxis]);
                RUNIC_ERR_FAIL_COND_V(partition == 0 || partition == count, nullptr);
            } else {
                partition = count / 2 + 1;
            }

            Node *node = CreateNodeWithVolume(nullptr, vol, nullptr);
            node->children[0] = TopDown(&rLeaves[0], partition, buThreshold);
            node->children[1] = TopDown(&rLeaves[partition], count - partition, buThreshold);
            node->children[0]->parent = node;
            node->children[1]->parent = node;
            return (node);
        } else {
            BottomUp(rLeaves, count);
            return (rLeaves[0]);
        }
    }
    return (rLeaves[0]);
}

DynamicBvh::Node *DynamicBvh::NodeSort(Node *rNode, Node *&rRoot) {
    Node *p = rNode->parent;
    RUNIC_ERR_FAIL_COND_V(!rNode->IsInternal(), nullptr);
    if (p > rNode) {
        const int i = rNode->GetIndexInParent();
        const int j = 1 - i;
        Node *s = p->children[j];
        Node *q = p->parent;
        RUNIC_ERR_FAIL_COND_V(rNode != p->children[i], nullptr);
        if (q) {
            q->children[p->GetIndexInParent()] = rNode;
        } else {
            rRoot = rNode;
        }
        s->parent = rNode;
        p->parent = rNode;
        rNode->parent = q;
        p->children[0] = rNode->children[0];
        p->children[1] = rNode->children[1];
        rNode->children[0]->parent = p;
        rNode->children[1]->parent = p;
        rNode->children[i] = p;
        rNode->children[j] = s;
        std::swap(p->volume, rNode->volume);
        return (p);
    }
    return (rNode);
}

void DynamicBvh::Clear() {
    if (m_BvhRoot) {
        RecurseDeleteNode(m_BvhRoot);
    }
    m_Lookahead = kLookaheadFromRoot;
    m_OptimizePath = 0;
}

void DynamicBvh::OptimizeBottomUp() {
    if (m_BvhRoot) {
        std::vector<Node *> leaves;
        FetchLeaves(m_BvhRoot, leaves);
        BottomUp(&leaves[0], static_cast<int>(leaves.size()));
        m_BvhRoot = leaves[0];
    }
}

void DynamicBvh::OptimizeTopDown(int buThreshold) {
    if (m_BvhRoot) {
        std::vector<Node *> leaves;
        FetchLeaves(m_BvhRoot, leaves);
        m_BvhRoot = TopDown(&leaves[0], static_cast<int>(leaves.size()), buThreshold);
    }
}

void DynamicBvh::OptimizeIncremental(int passes) {
    if (passes < 0) {
        passes = m_TotalLeaves;
    }
    if (passes > 0) {
        do {
            if (!m_BvhRoot) {
                break;
            }
            Node *node = m_BvhRoot;
            unsigned bit = 0;
            while (node->IsInternal()) {
                node = NodeSort(node, m_BvhRoot)->children[(m_OptimizePath >> bit) & 1];
                bit = (bit + 1) & (sizeof(unsigned) * CHAR_BIT - 1);
            }
            UpdateLeaf(node);
            ++m_OptimizePath;
        } while (--passes);
    }
}

DynamicBvh::Id DynamicBvh::Insert(const Math::AABB &box, void *userdata) {
    Volume volume;
    volume.min = box.position;
    volume.max = box.position + box.size;

    Node *leaf = CreateNodeWithVolume(nullptr, volume, userdata);
    InsertLeaf(m_BvhRoot, leaf);
    ++m_TotalLeaves;

    Id id;
    id.node = leaf;

    return id;
}

void DynamicBvh::UpdateLeaf(Node *rLeaf, int lookahead) {
    Node *root = RemoveLeaf(rLeaf);
    if (root) {
        if (lookahead >= 0) {
            for (int i = 0; (i < lookahead) && root->parent; ++i) {
                root = root->parent;
            }
        } else {
            root = m_BvhRoot;
        }
    }
    InsertLeaf(root, rLeaf);
}

bool DynamicBvh::Update(const Id &id, const Math::AABB &box) {
    RUNIC_ERR_FAIL_COND_V(!id.IsValid(), false);
    Node *leaf = id.node;

    Volume volume;
    volume.min = box.position;
    volume.max = box.position + box.size;

    if (Math::IsEqualApprox(leaf->volume.min, volume.min) && Math::IsEqualApprox(leaf->volume.max, volume.max)) {
        // noop
        return false;
    }

    Node *base = RemoveLeaf(leaf);
    if (base) {
        if (m_Lookahead >= 0) {
            for (int i = 0; (i < m_Lookahead) && base->parent; ++i) {
                base = base->parent;
            }
        } else {
            base = m_BvhRoot;
        }
    }
    leaf->volume = volume;
    InsertLeaf(base, leaf);
    return true;
}

void DynamicBvh::Remove(const Id &id) {
    RUNIC_ERR_FAIL_COND(!id.IsValid());
    Node *leaf = id.node;
    RemoveLeaf(leaf);
    DeleteNode(leaf);
    --m_TotalLeaves;
}

void DynamicBvh::ExtractLeaves(Node *node, std::vector<Id> *rElements) {
    if (node->IsInternal()) {
        ExtractLeaves(node->children[0], rElements);
        ExtractLeaves(node->children[1], rElements);
    } else {
        Id id;
        id.node = node;
        rElements->push_back(id);
    }
}

void DynamicBvh::SetIndex(std::uint32_t index) {
    RUNIC_ERR_FAIL_COND(m_BvhRoot != nullptr);
    m_Index = index;
}

std::uint32_t DynamicBvh::GetIndex() const { return m_Index; }

void DynamicBvh::GetElements(std::vector<Id> *rElements) {
    if (m_BvhRoot) {
        ExtractLeaves(m_BvhRoot, rElements);
    }
}

int DynamicBvh::GetLeafCount() const { return m_TotalLeaves; }
int DynamicBvh::GetMaxDepth() const {
    constexpr int kRootDepth = 1;
    if (m_BvhRoot) {
        int depth = kRootDepth;
        int maxDepth = 0;
        m_BvhRoot->GetMaxDepth(depth, maxDepth);
        return maxDepth;
    } else {
        return 0;
    }
}

DynamicBvh::~DynamicBvh() { Clear(); }

} // namespace Runic::Renderer::Detail
