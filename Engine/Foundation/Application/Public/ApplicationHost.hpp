#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "Application.hpp"
#include "CommandLine.hpp"
#include "FixedRingBuffer.hpp"
#include "LoopPolicy.hpp"

namespace Runic::Application {

// Runs one Application (RunicDocs › Application and LayerStack › Entry point): Run repeats RunFrame
// under the loop policy, and RunFrame is one complete frame, so a host that does not own the loop
// can drive one frame at a time.
class ApplicationHost {
  public:
    static constexpr std::size_t kEventQueueCapacity = 256;

    ApplicationHost(std::unique_ptr<Application> application, CommandLine command,
                    std::unique_ptr<LoopClock> clock = MakeSystemClock());
    ~ApplicationHost(); // Shutdown() if it has not run
    ApplicationHost(const ApplicationHost &) = delete;
    ApplicationHost &operator=(const ApplicationHost &) = delete;

    // Start, then frames until a stop is requested (or ApplicationSpec::maxFrames), then Shutdown.
    // Returns the exit code: kCleanExit for a clean stop, kLayerFailedExit when a layer failed to
    // attach.
    int Run();
    // Attaches the layers pushed before Run: the first EndOfFrame. On failure the layers that
    // attached are kept for Shutdown, which detaches them, and the exit code becomes
    // kLayerFailedExit.
    Core::Result<void> Start();
    // One complete frame: OnBeginFrame bottom-up, the queued events top-down, updates bottom-up,
    // renders bottom-up, then the EndOfFrame: the layer changes, then the MainThreadQueue.
    void RunFrame(const FrameTime &time);
    // Detaches every layer, top-down, then calls Application::OnStopped. Safe to call twice.
    void Shutdown();

    // Thread-safe and safe in a signal handler; the first request's exit code wins.
    void RequestStop(int exitCode) noexcept;
    // Any thread: queues a task for the main thread's next EndOfFrame (LayerContext::PostToMainThread).
    Core::Result<void> PostToMainThread(Core::Task task);
    // For a thread that keeps the queue instead of the host (an I/O system); valid while the host lives.
    MainThreadQueue &MainThread() noexcept;
    bool StopRequested() const noexcept;
    int ExitCode() const noexcept;
    std::uint64_t FramesRun() const noexcept;
    std::uint64_t DroppedEvents() const noexcept; // events the full queue refused
    LayerContext &Context() noexcept;
    Application &App() noexcept;

  private:
    class HostContext;

    std::unique_ptr<Application> m_Application;
    CommandLine m_Command;
    std::unique_ptr<LoopClock> m_Clock;
    std::unique_ptr<HostContext> m_Context;
    Core::FixedRingBuffer<AppEvent, kEventQueueCapacity> m_Events;
    MainThreadQueue m_MainThread;
    std::atomic<bool> m_StopRequested{false};
    std::atomic<int> m_ExitCode{kCleanExit};
    std::uint64_t m_Frames = 0;
    std::uint64_t m_DroppedEvents = 0;
    bool m_Started = false;
    bool m_ShutDown = false;
};

} // namespace Runic::Application
