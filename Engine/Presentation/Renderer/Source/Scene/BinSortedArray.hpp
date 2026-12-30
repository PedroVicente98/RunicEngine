/**************************************************************************/
/*  bin_sorted_array.h                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/templates/bin_sorted_array.h; rewritten in Runic types.
#pragma once

// Godot's BinSortedArray: an array kept in bins, the highest bin first, whose elements move between bins by swaps at
// the bins' limits. The scene cull keeps its instances' visibility data in one (its VisibilityArray), binned by the
// depth of their visibility parents. Godot's PagedArray and LocalVector are std::vectors, as everywhere in the module
// (ARCHITECTURE.md), so its set_page_pool, which hands the PagedArray its pool, has nothing to do and is not taken.
// Contract: ARCHITECTURE.md.

#include "Device/ErrorChecks.hpp"

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

template <typename T> class BinSortedArray {
    static constexpr std::string_view kErrorArea = "bin sorted array";
    // What Move answers for an index out of the array, and GetBinStart for a bin out of the bins (Godot's -1 and ~0U).
    static constexpr std::uint64_t kInvalidIndex = static_cast<std::uint64_t>(-1);
    static constexpr int kInvalidBinStart = static_cast<int>(~0U);

    std::vector<T> m_Array;
    std::vector<std::uint64_t> m_BinLimits;

    // Implement if elements need to keep track of their own index in the array.
    virtual void UpdateIdx(T & /*rElement*/, std::uint64_t /*idx*/) {}

    void Swap(std::uint64_t a, std::uint64_t b) {
        std::swap(m_Array[a], m_Array[b]);
        UpdateIdx(m_Array[a], a);
        UpdateIdx(m_Array[b], b);
    }

  public:
    std::uint64_t Insert(T &rElement, std::uint64_t bin) {
        m_Array.push_back(rElement);
        std::uint64_t newIdx = m_Array.size() - 1;
        UpdateIdx(rElement, newIdx);
        m_BinLimits[0] = newIdx;
        if (bin != 0) {
            newIdx = Move(newIdx, bin);
        }
        return newIdx;
    }

    std::uint64_t Move(std::uint64_t idx, std::uint64_t bin) {
        RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(idx, m_Array.size(), kInvalidIndex);

        std::uint64_t currentBin = m_BinLimits.size() - 1;
        while (idx > m_BinLimits[currentBin]) {
            currentBin--;
        }

        if (bin == currentBin) {
            return idx;
        }

        std::uint64_t currentIdx = idx;
        if (bin > currentBin) {
            while (bin > currentBin) {
                std::uint64_t swapIdx = 0;

                if (currentBin == m_BinLimits.size() - 1) {
                    m_BinLimits.push_back(0);
                } else {
                    m_BinLimits[currentBin + 1]++;
                    swapIdx = m_BinLimits[currentBin + 1];
                }

                if (currentIdx != swapIdx) {
                    Swap(currentIdx, swapIdx);
                    currentIdx = swapIdx;
                }

                currentBin++;
            }
        } else {
            while (bin < currentBin) {
                std::uint64_t swapIdx = m_BinLimits[currentBin];

                if (currentIdx != swapIdx) {
                    Swap(currentIdx, swapIdx);
                }

                if (currentBin == m_BinLimits.size() - 1 && m_BinLimits[currentBin] == 0) {
                    m_BinLimits.resize(m_BinLimits.size() - 1);
                } else {
                    m_BinLimits[currentBin]--;
                }
                currentIdx = swapIdx;
                currentBin--;
            }
        }

        return currentIdx;
    }

    void RemoveAt(std::uint64_t idx) {
        RUNIC_ERR_FAIL_UNSIGNED_INDEX(idx, m_Array.size());
        std::uint64_t newIdx = Move(idx, 0);
        std::uint64_t swapIdx = m_Array.size() - 1;

        if (newIdx != swapIdx) {
            Swap(newIdx, swapIdx);
        }

        if (m_BinLimits[0] > 0) {
            m_BinLimits[0]--;
        }

        m_Array.pop_back();
    }

    const T &operator[](std::uint64_t index) const { return m_Array[index]; }

    T &operator[](std::uint64_t index) { return m_Array[index]; }

    int GetBinCount() {
        if (m_Array.size() == 0) {
            return 0;
        }
        return static_cast<int>(m_BinLimits.size());
    }

    int GetBinStart(int bin) {
        RUNIC_ERR_FAIL_COND_V(bin >= GetBinCount(), kInvalidBinStart);
        if (static_cast<unsigned int>(bin) == m_BinLimits.size() - 1) {
            return 0;
        }
        return static_cast<int>(m_BinLimits[bin + 1] + 1);
    }

    int GetBinSize(int bin) {
        RUNIC_ERR_FAIL_COND_V(bin >= GetBinCount(), 0);
        if (static_cast<unsigned int>(bin) == m_BinLimits.size() - 1) {
            return static_cast<int>(m_BinLimits[bin] + 1);
        }
        return static_cast<int>(m_BinLimits[bin] - m_BinLimits[bin + 1]);
    }

    void Reset() {
        std::vector<T>().swap(m_Array);
        m_BinLimits.clear();
        m_BinLimits.push_back(0);
    }

    BinSortedArray() { m_BinLimits.push_back(0); }

    virtual ~BinSortedArray() { Reset(); }
};

} // namespace Runic::Renderer::Detail
