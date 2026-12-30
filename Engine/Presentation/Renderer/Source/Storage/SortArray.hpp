#pragma once
/**************************************************************************/
/*  sort_array.h                                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/templates/sort_array.h; rewritten in Runic types.
// Godot's SortArray: an introsort (median of three, a heap sort past the depth limit, a final insertion sort) over a
// raw array, which leaves equal elements in no set order; the forward renderer's render lists sort with it. Godot's
// DEBUG_ENABLED validation of the comparison runs in every build (D27). Godot's default Comparator (core/typedefs.h)
// comes with it. Contract: ARCHITECTURE.md.

#include "Device/ErrorChecks.hpp"

#include <cstdint>
#include <utility>

namespace Runic::Renderer::Detail {

// Godot's Comparator: a < b.
template <typename T> struct Comparator {
    bool operator()(const T &a, const T &b) const { return (a < b); }
};

// SORT_ARRAY_VALIDATE_ENABLED: Godot's debug builds, here every build (D27).
inline constexpr bool kSortArrayValidateEnabled = true;

template <typename T, typename ComparatorType = Comparator<T>, bool kValidate = kSortArrayValidateEnabled>
class SortArray {
    static constexpr const char *kErrorArea = "sort array";

    enum : std::int64_t { INTROSORT_THRESHOLD = 16 };

  public:
    ComparatorType compare;

    inline std::int64_t Median3Index(const T *ptr, std::int64_t aIndex, std::int64_t bIndex,
                                     std::int64_t cIndex) const {
        const T &a = ptr[aIndex];
        const T &b = ptr[bIndex];
        const T &c = ptr[cIndex];
        if (compare(a, b)) {
            if (compare(b, c)) {
                return bIndex;
            } else if (compare(a, c)) {
                return cIndex;
            } else {
                return aIndex;
            }
        } else if (compare(a, c)) {
            return aIndex;
        } else if (compare(b, c)) {
            return cIndex;
        } else {
            return bIndex;
        }
    }

    inline std::int64_t Bitlog(std::int64_t n) const {
        std::int64_t k;
        for (k = 0; n != 1; n >>= 1) {
            ++k;
        }
        return k;
    }

    /* Heap / Heapsort functions */

    inline void PushHeap(std::int64_t first, std::int64_t holeIdx, std::int64_t topIndex, T value, T *array) const {
        std::int64_t parent = (holeIdx - 1) / 2;
        while (holeIdx > topIndex && compare(array[first + parent], value)) {
            array[first + holeIdx] = array[first + parent];
            holeIdx = parent;
            parent = (holeIdx - 1) / 2;
        }
        array[first + holeIdx] = value;
    }

    inline void PopHeap(std::int64_t first, std::int64_t last, std::int64_t result, T value, T *array) const {
        array[result] = array[first];
        AdjustHeap(first, 0, last - first, value, array);
    }
    inline void PopHeap(std::int64_t first, std::int64_t last, T *array) const {
        PopHeap(first, last - 1, last - 1, array[last - 1], array);
    }

    inline void AdjustHeap(std::int64_t first, std::int64_t holeIdx, std::int64_t len, T value, T *array) const {
        std::int64_t topIndex = holeIdx;
        std::int64_t secondChild = 2 * holeIdx + 2;

        while (secondChild < len) {
            if (compare(array[first + secondChild], array[first + (secondChild - 1)])) {
                secondChild--;
            }

            array[first + holeIdx] = array[first + secondChild];
            holeIdx = secondChild;
            secondChild = 2 * (secondChild + 1);
        }

        if (secondChild == len) {
            array[first + holeIdx] = array[first + (secondChild - 1)];
            holeIdx = secondChild - 1;
        }
        PushHeap(first, holeIdx, topIndex, value, array);
    }

    inline void SortHeap(std::int64_t first, std::int64_t last, T *array) const {
        while (last - first > 1) {
            PopHeap(first, last--, array);
        }
    }

    inline void MakeHeap(std::int64_t first, std::int64_t last, T *array) const {
        if (last - first < 2) {
            return;
        }
        std::int64_t len = last - first;
        std::int64_t parent = (len - 2) / 2;

        while (true) {
            AdjustHeap(first, parent, len, array[first + parent], array);
            if (parent == 0) {
                return;
            }
            parent--;
        }
    }

    inline void PartialSort(std::int64_t first, std::int64_t last, std::int64_t middle, T *array) const {
        MakeHeap(first, middle, array);
        for (std::int64_t i = middle; i < last; i++) {
            if (compare(array[i], array[first])) {
                PopHeap(first, middle, i, array[i], array);
            }
        }
        SortHeap(first, middle, array);
    }

    inline void PartialSelect(std::int64_t first, std::int64_t last, std::int64_t middle, T *array) const {
        MakeHeap(first, middle, array);
        for (std::int64_t i = middle; i < last; i++) {
            if (compare(array[i], array[first])) {
                PopHeap(first, middle, i, array[i], array);
            }
        }
    }

    inline std::int64_t Partitioner(std::int64_t first, std::int64_t last, std::int64_t pivot, T *array) const {
        const std::int64_t unmodifiedFirst = first;
        const std::int64_t unmodifiedLast = last;
        const T *pivotElementLocation = &array[pivot];

        while (true) {
            while (first != pivot && compare(array[first], *pivotElementLocation)) {
                if constexpr (kValidate) {
                    if (first == unmodifiedLast - 1) [[unlikely]] {
                        RUNIC_ERR_PRINT("bad comparison function; sorting will be broken");
                        break;
                    }
                }
                first++;
            }
            last--;
            while (last != pivot && compare(*pivotElementLocation, array[last])) {
                if constexpr (kValidate) {
                    if (last == unmodifiedFirst) [[unlikely]] {
                        RUNIC_ERR_PRINT("bad comparison function; sorting will be broken");
                        break;
                    }
                }
                last--;
            }

            if (first >= last) {
                return first;
            }

            if (pivotElementLocation == &array[first]) {
                pivotElementLocation = &array[last];
            } else if (pivotElementLocation == &array[last]) {
                pivotElementLocation = &array[first];
            }
            std::swap(array[first], array[last]);
            first++;
        }
    }

    inline void Introsort(std::int64_t first, std::int64_t last, T *array, std::int64_t maxDepth) const {
        while (last - first > INTROSORT_THRESHOLD) {
            if (maxDepth == 0) {
                PartialSort(first, last, last, array);
                return;
            }

            maxDepth--;

            std::int64_t cut =
                Partitioner(first, last, Median3Index(array, first, first + (last - first) / 2, last - 1), array);

            Introsort(cut, last, array, maxDepth);
            last = cut;
        }
    }

    inline void Introselect(std::int64_t first, std::int64_t nth, std::int64_t last, T *array,
                            std::int64_t maxDepth) const {
        while (last - first > 3) {
            if (maxDepth == 0) {
                PartialSelect(first, last, nth + 1, array);
                std::swap(array[first], array[nth]);
                return;
            }

            maxDepth--;

            std::int64_t cut =
                Partitioner(first, last, Median3Index(array, first, first + (last - first) / 2, last - 1), array);

            if (cut <= nth) {
                first = cut;
            } else {
                last = cut;
            }
        }

        InsertionSort(first, last, array);
    }

    inline void UnguardedLinearInsert(std::int64_t last, T value, T *array) const {
        std::int64_t next = last - 1;
        while (compare(value, array[next])) {
            if constexpr (kValidate) {
                if (next == 0) [[unlikely]] {
                    RUNIC_ERR_PRINT("bad comparison function; sorting will be broken");
                    break;
                }
            }
            array[last] = array[next];
            last = next;
            next--;
        }
        array[last] = value;
    }

    inline void LinearInsert(std::int64_t first, std::int64_t last, T *array) const {
        T val = array[last];
        if (compare(val, array[first])) {
            for (std::int64_t i = last; i > first; i--) {
                array[i] = array[i - 1];
            }

            array[first] = val;
        } else {
            UnguardedLinearInsert(last, val, array);
        }
    }

    inline void InsertionSort(std::int64_t first, std::int64_t last, T *array) const {
        if (first == last) {
            return;
        }
        for (std::int64_t i = first + 1; i != last; i++) {
            LinearInsert(first, i, array);
        }
    }

    inline void UnguardedInsertionSort(std::int64_t first, std::int64_t last, T *array) const {
        for (std::int64_t i = first; i != last; i++) {
            UnguardedLinearInsert(i, array[i], array);
        }
    }

    inline void FinalInsertionSort(std::int64_t first, std::int64_t last, T *array) const {
        if (last - first > INTROSORT_THRESHOLD) {
            InsertionSort(first, first + INTROSORT_THRESHOLD, array);
            UnguardedInsertionSort(first + INTROSORT_THRESHOLD, last, array);
        } else {
            InsertionSort(first, last, array);
        }
    }

    inline void SortRange(std::int64_t first, std::int64_t last, T *array) const {
        if (first != last) {
            Introsort(first, last, array, Bitlog(last - first) * 2);
            FinalInsertionSort(first, last, array);
        }
    }

    inline void Sort(T *array, std::int64_t len) const { SortRange(0, len, array); }

    inline void NthElement(std::int64_t first, std::int64_t last, std::int64_t nth, T *array) const {
        if (first == last || nth == last) {
            return;
        }
        Introselect(first, nth, last, array, Bitlog(last - first) * 2);
    }
};

} // namespace Runic::Renderer::Detail
