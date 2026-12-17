#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "AppEvent.hpp"
#include "FrameTime.hpp"
#include "Result.hpp"
#include "Task.hpp"

namespace Runic::Application {

class CommandLine;
class Layer;

// The exit codes the Engine stops with: a clean stop, and a layer that failed to attach or to
// change at the EndOfFrame. A program may add its own.
inline constexpr int kCleanExit = 0;
inline constexpr int kLayerFailedExit = 1;

// What a layer may ask of the host that runs it. It is handed to OnAttach and lives as long as the
// host, so a layer may keep it; there is no global application to reach instead (RunicDocs ›
// Application and LayerStack › Implementation rules).
class LayerContext {
  public:
    virtual ~LayerContext() = default;

    // The process's command line, every argument unchanged.
    virtual const CommandLine &Command() const = 0;
    // Frames completed so far.
    virtual std::uint64_t FramesRun() const = 0;
    // Queues an event, dispatched top-down at the start of the next frame. A full queue drops it
    // and counts the drop.
    virtual void PostEvent(const AppEvent &event) = 0;
    // The loop ends after the current frame's EndOfFrame. The first request's exit code wins.
    // Thread-safe.
    virtual void RequestStop(int exitCode) = 0;
    // Queues work for the main thread, run at this frame's EndOfFrame (after the layer changes)
    // when called from the main thread, or at the next EndOfFrame from any other thread. Never
    // blocks: a full MainThreadQueue refuses the task with an error and counts it.
    virtual Core::Result<void> PostToMainThread(Core::Task task) = 0;

    // Layer changes, applied in the order asked at the frame's EndOfFrame, never during a frame.
    virtual void PushLayer(std::unique_ptr<Layer> layer) = 0;
    virtual void PushOverlay(std::unique_ptr<Layer> overlay) = 0;
    virtual void PopLayer(const Layer &layer) = 0; // detached, then destroyed
    virtual void ReplaceLayer(const Layer &current,
                              std::unique_ptr<Layer> replacement) = 0; // current detaches first
    // Visits every layer bottom to top, then the overlays bottom to top (DEV-1: the development
    // overlay calls each layer's OnDevUI this way). A context without a stack visits none.
    virtual void ForEachLayer(const std::function<void(Layer &)> &visit);
};

// A coarse feature of an executable (RunicDocs › Application and LayerStack): it receives events
// top-down and is updated and rendered bottom-up. The LayerStack owns it; it never blocks (I/O runs
// on other threads and enqueues).
class Layer {
  public:
    explicit Layer(std::string name);
    virtual ~Layer();
    Layer(const Layer &) = delete;
    Layer &operator=(const Layer &) = delete;

    const std::string &Name() const noexcept;

    // Acquires resources. An error detaches nothing else by itself: the host stops the application
    // with exit code 1.
    virtual Core::Result<void> OnAttach(LayerContext &context);
    // Releases everything OnAttach acquired.
    virtual void OnDetach();
    // Bottom to top, at the start of every frame, before the queued events are dispatched: a layer
    // that turns another system's input into AppEvents (the window layer) posts them here, so they
    // are dispatched in the same frame.
    virtual void OnBeginFrame();
    // Top to bottom; set event.handled to stop the event here.
    virtual void OnEvent(AppEvent &event);
    // Bottom to top, once per frame.
    virtual void OnUpdate(const FrameTime &time);
    // Bottom to top, after every layer's OnUpdate (the client and the tools draw here).
    virtual void OnRender();
    // Development builds only (DEV-1): the development overlay calls it on every layer, bottom to top,
    // inside its ImGui frame, and the layer draws its own windows. Nothing calls it in a shipping build.
    virtual void OnDevUI();

  private:
    std::string m_Name;
};

} // namespace Runic::Application
