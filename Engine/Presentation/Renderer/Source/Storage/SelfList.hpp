#pragma once
/**************************************************************************/
/*  self_list.h                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/templates/self_list.h; rewritten in Runic types.
// Godot's SelfList: a doubly linked list whose links live in each element, so an element knows whether it is queued
// and leaves its list when it goes (the material storage's update queue). Godot's sort and sort_custom (its SortList)
// wait for a user that sorts one. Contract: ARCHITECTURE.md.

#include "Assert.hpp"

namespace Runic::Renderer::Detail {

/**
 * A doubly linked list, implemented by storing the previous and next
 * pointer in each element rather than a separate allocation.
 *
 * This class is not trivially relocatable, which makes
 * usage like `Vector<SelfList<T>>` impossible (see GH-100509).
 */
template <typename T> class [[nodiscard]] SelfList {
  public:
    class List {
        SelfList<T> *m_First = nullptr;
        SelfList<T> *m_Last = nullptr;

      public:
        void Add(SelfList<T> *elem) {
            if (elem->m_Root) {
                RUNIC_ASSERT(false && "the element is in a list already");
                return;
            }

            elem->m_Root = this;
            elem->m_Next = m_First;
            elem->m_Prev = nullptr;

            if (m_First) {
                m_First->m_Prev = elem;

            } else {
                m_Last = elem;
            }

            m_First = elem;
        }

        void AddLast(SelfList<T> *elem) {
            if (elem->m_Root) {
                RUNIC_ASSERT(false && "the element is in a list already");
                return;
            }

            elem->m_Root = this;
            elem->m_Next = nullptr;
            elem->m_Prev = m_Last;

            if (m_Last) {
                m_Last->m_Next = elem;

            } else {
                m_First = elem;
            }

            m_Last = elem;
        }

        void Remove(SelfList<T> *elem) {
            if (elem->m_Root != this) {
                RUNIC_ASSERT(false && "the element is not in this list");
                return;
            }
            if (elem->m_Next) {
                elem->m_Next->m_Prev = elem->m_Prev;
            }

            if (elem->m_Prev) {
                elem->m_Prev->m_Next = elem->m_Next;
            }

            if (m_First == elem) {
                m_First = elem->m_Next;
            }

            if (m_Last == elem) {
                m_Last = elem->m_Prev;
            }

            elem->m_Next = nullptr;
            elem->m_Prev = nullptr;
            elem->m_Root = nullptr;
        }

        void Clear() {
            while (m_First) {
                Remove(m_First);
            }
        }

        struct ConstIterator {
            const T &operator*() const { return *e->Self(); }
            const T *operator->() const { return e->Self(); }

            ConstIterator &operator++() {
                e = e->Next();
                return *this;
            }

            ConstIterator &operator--() {
                e = e->Prev();
                return *this;
            }

            bool operator==(const ConstIterator &other) const { return e == other.e; }
            bool operator!=(const ConstIterator &other) const { return e != other.e; }

            ConstIterator(const SelfList<T> *elem) { e = elem; }
            ConstIterator() {}
            ConstIterator(const ConstIterator &it) { e = it.e; }

          private:
            const SelfList<T> *e = nullptr;
        };

        struct Iterator {
            T &operator*() const { return *e->Self(); }
            T *operator->() const { return e->Self(); }

            Iterator &operator++() {
                e = e->Next();
                return *this;
            }

            Iterator &operator--() {
                e = e->Prev();
                return *this;
            }

            bool operator==(const Iterator &other) const { return e == other.e; }
            bool operator!=(const Iterator &other) const { return e != other.e; }

            Iterator(SelfList<T> *elem) { e = elem; }
            Iterator() {}
            Iterator(const Iterator &it) { e = it.e; }

            operator ConstIterator() const { return ConstIterator(e); }

          private:
            SelfList<T> *e = nullptr;
        };

        Iterator begin() { return Iterator(First()); }
        Iterator end() { return Iterator(nullptr); }

        ConstIterator begin() const { return ConstIterator(First()); }
        ConstIterator end() const { return ConstIterator(nullptr); }

        SelfList<T> *First() { return m_First; }
        const SelfList<T> *First() const { return m_First; }

        List() = default;
        // Forbid copying, which has broken behavior.
        List(const List &) = delete;
        void operator=(const List &) = delete;

        ~List() {
            // A self list must be empty on destruction.
            RUNIC_ASSERT(m_First == nullptr);
        }
    };

  private:
    List *m_Root = nullptr;
    T *m_Self = nullptr;
    SelfList<T> *m_Next = nullptr;
    SelfList<T> *m_Prev = nullptr;

  public:
    bool InList() const { return m_Root; }
    void RemoveFromList() {
        if (m_Root) {
            m_Root->Remove(this);
        }
    }
    SelfList<T> *Next() { return m_Next; }
    SelfList<T> *Prev() { return m_Prev; }
    const SelfList<T> *Next() const { return m_Next; }
    const SelfList<T> *Prev() const { return m_Prev; }
    T *Self() const { return m_Self; }

    // Forbid copying, which has broken behavior.
    SelfList(const SelfList<T> &) = delete;
    void operator=(const SelfList<T> &) = delete;

    SelfList(T *self) { m_Self = self; }

    ~SelfList() {
        if (m_Root) {
            m_Root->Remove(this);
        }
    }
};

} // namespace Runic::Renderer::Detail
