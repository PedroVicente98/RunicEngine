// REN-6 checkpoint 2, step 1: Godot's BinSortedArray (core/templates/bin_sorted_array.h) in Runic types. Godot has no
// test of it: these insert, move and remove elements at random and check after each step that every bin holds its
// elements and only them, the highest bin first, and that each element's index, which it tracks as the scene cull's
// visibility data do, is where it is.
#include "Scene/BinSortedArray.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <random>
#include <vector>

using namespace Runic::Renderer::Detail;

namespace {

struct Tracked {
    int id = 0;
    std::vector<std::uint64_t> *indices = nullptr;
};

class TrackedArray : public BinSortedArray<Tracked> {
    void UpdateIdx(Tracked &rElement, std::uint64_t idx) override { (*rElement.indices)[rElement.id] = idx; }
};

void ExpectBinsHold(TrackedArray &array, const std::map<int, int> &binOf, const std::vector<std::uint64_t> &indices) {
    int total = 0;
    int expectedStart = 0;
    for (int bin = array.GetBinCount() - 1; bin >= 0; --bin) {
        const int start = array.GetBinStart(bin);
        const int size = array.GetBinSize(bin);
        EXPECT_EQ(start, expectedStart) << "bin " << bin << ": the bins follow each other, the highest first";
        for (int i = start; i < start + size; ++i) {
            const int id = array[static_cast<std::uint64_t>(i)].id;
            EXPECT_EQ(binOf.at(id), bin) << "element " << id << " at " << i;
        }
        expectedStart = start + size;
        total += size;
    }
    EXPECT_EQ(total, static_cast<int>(binOf.size()));
    for (const auto &[id, bin] : binOf) {
        EXPECT_EQ(array[indices[id]].id, id) << "element " << id << " tracks its index";
    }
}

} // namespace

TEST(BinSortedArray, BinsKeepTheirElementsThroughInsertsMovesAndRemovals) {
    constexpr int kElements = 300;
    constexpr int kBins = 5;
    std::mt19937 random(20261230);
    std::uniform_int_distribution<int> anyBin(0, kBins - 1);
    std::vector<std::uint64_t> indices(kElements);
    std::map<int, int> binOf;
    TrackedArray array;

    for (int id = 0; id < kElements; ++id) {
        Tracked element{id, &indices};
        const int bin = anyBin(random);
        const std::uint64_t index = array.Insert(element, static_cast<std::uint64_t>(bin));
        binOf[id] = bin;
        EXPECT_EQ(indices[id], index);
        if (id % 37 == 0) {
            ExpectBinsHold(array, binOf, indices);
        }
    }
    ExpectBinsHold(array, binOf, indices);

    for (int step = 0; step < 600; ++step) {
        auto it = binOf.begin();
        std::advance(it, std::uniform_int_distribution<int>(0, static_cast<int>(binOf.size()) - 1)(random));
        const int id = it->first;
        if (step % 3 == 0) {
            array.RemoveAt(indices[id]);
            binOf.erase(it);
        } else {
            const int bin = anyBin(random);
            const std::uint64_t index = array.Move(indices[id], static_cast<std::uint64_t>(bin));
            EXPECT_EQ(index, indices[id]);
            it->second = bin;
        }
        ExpectBinsHold(array, binOf, indices);
        if (binOf.empty()) {
            break;
        }
    }
}

TEST(BinSortedArray, AnEmptyArrayHasNoBinsAndResetEmptiesIt) {
    std::vector<std::uint64_t> indices(2);
    TrackedArray array;
    EXPECT_EQ(array.GetBinCount(), 0);
    Tracked a{0, &indices};
    Tracked b{1, &indices};
    array.Insert(a, 2);
    array.Insert(b, 0);
    EXPECT_EQ(array.GetBinCount(), 3);
    EXPECT_EQ(array.GetBinSize(2), 1);
    EXPECT_EQ(array.GetBinSize(1), 0);
    EXPECT_EQ(array.GetBinSize(0), 1);
    EXPECT_EQ(array.GetBinStart(3), -1); // past the bins: Godot's error and ~0U
    array.Reset();
    EXPECT_EQ(array.GetBinCount(), 0);
}
