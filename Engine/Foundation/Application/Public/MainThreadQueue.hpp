#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "MpscQueue.hpp"
#include "Result.hpp"
#include "Task.hpp"

// The main thread's queue (RunicDocs › Concurrency and names; the threading design of Phase A):
// any thread posts a Task, and the host drains the queue on the main thread at the EndOfFrame,
// after the frame's layer changes. Bounded and never blocking (decision P4, provisional): a full
// queue refuses the task with an error, counts it and logs the first refusal. It is for occasional
// work (an asset finished loading, a file changed); every large flow has its own queue.

namespace Runic::Application {

inline constexpr std::size_t kDefaultMainThreadQueueCapacity = 1024;

class MainThreadQueue {
  public:
    explicit MainThreadQueue(std::size_t capacity = kDefaultMainThreadQueueCapacity);
    MainThreadQueue(const MainThreadQueue &) = delete;
    MainThreadQueue &operator=(const MainThreadQueue &) = delete;

    // Any thread. Never blocks or allocates; fails when the queue is full.
    Core::Result<void> Post(Core::Task task);
    // The main thread only: runs, in the order they were posted, the tasks queued when it starts;
    // a task a running task posts waits for the next Drain. Returns how many ran.
    std::size_t Drain();

    std::size_t Capacity() const noexcept;
    std::uint64_t Refused() const noexcept; // tasks a full queue refused, any thread

  private:
    Core::MpscQueue<Core::Task> m_Tasks;
    std::atomic<std::size_t> m_Pending{0};
    std::atomic<std::uint64_t> m_Refused{0};
};

} // namespace Runic::Application
