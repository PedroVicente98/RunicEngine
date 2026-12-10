// MainThreadQueue (MainThreadQueue.hpp): tasks from any thread, run on the main thread at the
// EndOfFrame.

#include "MainThreadQueue.hpp"

#include "Log.hpp"

#include <utility>

namespace Runic::Application {

MainThreadQueue::MainThreadQueue(std::size_t capacity) : m_Tasks(capacity) {}

Core::Result<void> MainThreadQueue::Post(Core::Task task) {
    // Counted before the push, so Drain never sees more tasks than m_Pending says.
    m_Pending.fetch_add(1, std::memory_order_relaxed);
    if (m_Tasks.TryPush(std::move(task))) {
        return {};
    }
    m_Pending.fetch_sub(1, std::memory_order_relaxed);
    if (m_Refused.fetch_add(1, std::memory_order_relaxed) == 0) {
        RUNIC_LOG_WARNING("the MainThreadQueue is full ({} tasks): tasks are refused", m_Tasks.Capacity());
    }
    return Core::Fail("the MainThreadQueue is full");
}

std::size_t MainThreadQueue::Drain() {
    const std::size_t queued = m_Pending.load(std::memory_order_relaxed);
    const std::size_t ran = m_Tasks.DrainInto([](Core::Task &&task) { task(); }, queued);
    m_Pending.fetch_sub(ran, std::memory_order_relaxed);
    return ran;
}

std::size_t MainThreadQueue::Capacity() const noexcept { return m_Tasks.Capacity(); }
std::uint64_t MainThreadQueue::Refused() const noexcept { return m_Refused.load(std::memory_order_relaxed); }

} // namespace Runic::Application
