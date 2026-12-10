#pragma once

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

// A move-only callable stored inside the object: what crosses to another thread as work (the
// MainThreadQueue's tasks). A callable larger than kTaskInlineBytes does not compile, so posting a
// task never allocates; capture a pointer or an ID instead of a large value.

namespace Runic::Core {

inline constexpr std::size_t kTaskInlineBytes = 64;

class Task {
  public:
    Task() noexcept = default;

    template <class F, class = std::enable_if_t<!std::is_same_v<std::decay_t<F>, Task>>>
    Task(F &&callable) noexcept(std::is_nothrow_constructible_v<std::decay_t<F>, F &&>) {
        using Stored = std::decay_t<F>;
        static_assert(std::is_invocable_r_v<void, Stored &>, "a Task is called with no arguments");
        static_assert(sizeof(Stored) <= kTaskInlineBytes,
                      "a Task's callable is larger than kTaskInlineBytes: capture less");
        static_assert(alignof(Stored) <= alignof(std::max_align_t), "a Task's callable is over-aligned");
        static_assert(std::is_nothrow_move_constructible_v<Stored>, "a Task's callable must move without throwing");
        ::new (static_cast<void *>(m_Storage)) Stored(std::forward<F>(callable));
        m_Ops = &kOpsFor<Stored>;
    }

    Task(Task &&other) noexcept { MoveFrom(other); }
    Task &operator=(Task &&other) noexcept {
        if (this != &other) {
            Reset();
            MoveFrom(other);
        }
        return *this;
    }
    Task(const Task &) = delete;
    Task &operator=(const Task &) = delete;
    ~Task() { Reset(); }

    explicit operator bool() const noexcept { return m_Ops != nullptr; }

    // Calls the callable; an empty task does nothing.
    void operator()() {
        if (m_Ops != nullptr) {
            m_Ops->invoke(m_Storage);
        }
    }

    // Destroys the callable; the task becomes empty.
    void Reset() noexcept {
        if (m_Ops != nullptr) {
            m_Ops->destroy(m_Storage);
            m_Ops = nullptr;
        }
    }

  private:
    struct Ops {
        void (*invoke)(void *);
        void (*move)(void *from, void *to) noexcept;
        void (*destroy)(void *) noexcept;
    };

    template <class Stored>
    static constexpr Ops kOpsFor = {
        [](void *self) { (*std::launder(static_cast<Stored *>(self)))(); },
        [](void *from, void *to) noexcept {
            Stored *source = std::launder(static_cast<Stored *>(from));
            ::new (to) Stored(std::move(*source));
            source->~Stored();
        },
        [](void *self) noexcept { std::launder(static_cast<Stored *>(self))->~Stored(); },
    };

    void MoveFrom(Task &other) noexcept {
        if (other.m_Ops != nullptr) {
            other.m_Ops->move(other.m_Storage, m_Storage);
            m_Ops = other.m_Ops;
            other.m_Ops = nullptr;
        }
    }

    alignas(std::max_align_t) unsigned char m_Storage[kTaskInlineBytes];
    const Ops *m_Ops = nullptr;
};

} // namespace Runic::Core
