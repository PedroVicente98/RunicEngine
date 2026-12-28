#pragma once
// The scene renderer's handle pool (REN-3; it served the device until REN-6 step 3 moved it to Core's RidOwner):
// the slots behind the storages' and the scene's handles. Godot's RID_Owner plays this part; the storages move to
// it when REN-6 ports Godot's (steps 5 and 6).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Runic::Renderer::Detail {

// Slots with generations: a handle is (generation << 32) | (slot + 1), so 0 is never a handle and a
// freed slot's old handles stop resolving.
template <class T> class HandlePool {
  public:
    std::uint64_t Insert(T value) {
        std::uint32_t slot = 0;
        if (!m_Free.empty()) {
            slot = m_Free.back();
            m_Free.pop_back();
        } else {
            slot = static_cast<std::uint32_t>(m_Slots.size());
            m_Slots.emplace_back();
        }
        m_Slots[slot].value = std::move(value);
        return (static_cast<std::uint64_t>(m_Slots[slot].generation) << kGenerationShift) | (slot + 1);
    }

    T *Get(std::uint64_t handle) {
        Slot *slot = Find(handle);
        return slot != nullptr ? &*slot->value : nullptr;
    }
    const T *Get(std::uint64_t handle) const { return const_cast<HandlePool *>(this)->Get(handle); }

    std::optional<T> Remove(std::uint64_t handle) {
        Slot *slot = Find(handle);
        if (slot == nullptr) {
            return std::nullopt;
        }
        std::optional<T> value = std::move(slot->value);
        slot->value.reset();
        slot->generation++;
        m_Free.push_back(static_cast<std::uint32_t>((handle & kSlotMask) - 1));
        return value;
    }

    // Calls f(handle, value) for every value, oldest slot first.
    template <class F> void ForEach(F &&f) {
        for (std::size_t i = 0; i < m_Slots.size(); i++) {
            if (m_Slots[i].value) {
                f((static_cast<std::uint64_t>(m_Slots[i].generation) << kGenerationShift) | (i + 1), *m_Slots[i].value);
            }
        }
    }

    // Removes every value, oldest slot first.
    template <class F> void Drain(F &&f) {
        for (Slot &slot : m_Slots) {
            if (slot.value) {
                f(*slot.value);
                slot.value.reset();
            }
        }
    }

  private:
    static constexpr unsigned kGenerationShift = 32;
    static constexpr std::uint64_t kSlotMask = 0xFFFFFFFFull;
    struct Slot {
        std::optional<T> value;
        std::uint32_t generation = 1;
    };
    Slot *Find(std::uint64_t handle) {
        const std::uint64_t index = handle & kSlotMask;
        if (index == 0 || index > m_Slots.size()) {
            return nullptr;
        }
        Slot &slot = m_Slots[index - 1];
        if (!slot.value || slot.generation != (handle >> kGenerationShift)) {
            return nullptr;
        }
        return &slot;
    }
    std::vector<Slot> m_Slots;
    std::vector<std::uint32_t> m_Free;
};

} // namespace Runic::Renderer::Detail
