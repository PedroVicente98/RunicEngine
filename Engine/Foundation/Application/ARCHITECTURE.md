# Runic::Application — module contract

Group: Foundation · Headless: **yes** · Target: `Runic::Application` (`runic_application`) · Packages: APP-1

Source: RunicDocs › Architecture › Application and LayerStack (Engine); Repositories, build targets and processes
(Engine modules, Three event families); Concurrency and names (Engine); Modules, work packages and the implementation
contract (APP-1); the threading design of Phase A (artifact "Runic Desenho de threads", version 2). Status: **APP-1
implemented** (v4's slice 1; Phase A's slice 1 adds the MainThreadQueue, `PostToMainThread`, `OnBeginFrame` and the
text and gamepad events the SDL3 window layer posts; DEV-1, Phase A's slice 5, adds the `OnDevUI` hook RunicDocs'
Layer has and `LayerContext::ForEachLayer`, which the development overlay walks). The folder map is [README.md](README.md); the package is
[RunicEngine#8](https://github.com/PedroVicente98/RunicEngine/issues/8).

## Purpose

Every executable is an Application on the Engine's ApplicationHost: a stack of layers that receives events top-down
and is updated and rendered bottom-up, while the simulation's own order stays inside its scheduler. This module owns
the entry point, the host's loop and frame, the LayerStack and its EndOfFrame, the loop policies and the
application events, and the MainThreadQueue other threads post work to. The window is Runic::Window (WIN-1): its
window layer sits at the bottom of a client's stack and posts AppEvents from `OnBeginFrame`.

## Public API

Namespace `Runic::Application`, with no exception (slice 1 decision D2): the class `Application` is written
`Runic::Application::Application` by the executables, once, in `CreateApplication`.

| Header | Holds |
| --- | --- |
| `EntryPoint.hpp` | `CreateApplication(const CommandLine&)`, which each executable defines; `Detail::RunMain`; `RUNIC_ENTRY_POINT()`, which defines `main()` where an executable expands it, once, next to its `CreateApplication` |
| `Application.hpp` | `ApplicationSpec` (name, loop policy at `Core::kMasterTicksPerSecond` by default, frame limit or `kRunUntilStopped`, the MainThreadQueue's capacity) and `Application` (its layers, `OnStopped`) |
| `ApplicationHost.hpp` | `ApplicationHost`: `Run`, `Start`, `RunFrame(const FrameTime&)`, `Shutdown`, `RequestStop`, `PostToMainThread`, `MainThread` |
| `Layer.hpp` | `Layer` (attach, detach, begin frame, event, update, render, and `OnDevUI` for the development overlay), `LayerContext` (what a layer may ask of the host, `PostToMainThread` and `ForEachLayer` included) and the exit codes `kCleanExit` and `kLayerFailedExit` |
| `LayerStack.hpp` | `LayerStack`: layers and overlays as separate ranges, changes queued for the EndOfFrame |
| `AppEvent.hpp` | `AppEvent` over key (keycode and scancode), mouse button, mouse motion, wheel, resize (pixels), focus, text input, text editing (an input method's composition), gamepad device, button and axis, and quit-request events, each type with its `kName`; `EventText` (UTF-8 inline, `kTextEventBytes`) and `CopyTextPrefix`; `AppEventName`; `kNoKey`, `kNoScancode`, `kNoModifiers` and the modifier bits |
| `MainThreadQueue.hpp` | `MainThreadQueue` (`Post` from any thread, `Drain` on the main thread, `Capacity`, `Refused`) and `kDefaultMainThreadQueueCapacity` (1024) |
| `FrameTime.hpp` | `FrameTime`: the frame number, the delta and the time since the first frame, in `Core::Duration` |
| `LoopPolicy.hpp` | `LoopPolicy::Fixed(hz)` and `LoopPolicy::PacedByTopLayer()`; `LoopClock` and `MakeSystemClock` |
| `CommandLine.hpp` | `CommandLine`: UTF-8 on every platform, argv[0] first, every argument unchanged; `QuitAfterFrames` and its flag `kQuitAfterFlag` |

**Where `main()` is defined.** Not in the module's static library: it would also be linked into the module's own test
executable, which already gets one from GoogleTest. Not by including a header either (APP-1 until 2026-11-15): a
function defined in a header is defined again in every source file that includes it, an ODR violation the linker
reports as a second `main()`. The executable expands `RUNIC_ENTRY_POINT()` once, so `main()` is defined in its own
source file, while its body stays the Engine's (`Detail::RunMain`) and `EntryPoint.hpp` only declares.

## Owns

- `main()`'s behavior: the console log sink (Info and below to stdout, warnings and errors to stderr), Core's
  process-wide setup (Godot's register_core_types: `Core::CryptoCore::Initialize`, and `Finalize` once the program
  has ended; REN-6 checkpoint 1, decision D80), SIGINT and SIGTERM as a stop request, `CreateApplication`, then the
  host.
- The frame: every `OnBeginFrame` bottom-up (the window layer posts the frame's input here), the queued events
  top-down, every `OnUpdate` bottom-up, every `OnRender` bottom-up, then the EndOfFrame: the layer changes, the only
  place layers change, then the MainThreadQueue's tasks. A stop request ends the loop after the current frame's
  EndOfFrame.
- The MainThreadQueue: bounded (`ApplicationSpec::mainThreadQueueCapacity`, 1024 by default), drained once per
  EndOfFrame, only the tasks queued when the drain starts. `Post` never blocks or allocates (a `Core::Task` stores its
  callable inline); a full queue refuses with an error, counts the refusal and logs the first (threading design P4,
  provisional). Tasks still queued at shutdown are destroyed without running.
- The loop: `Fixed` sleeps until frame n's deadline, `TickRate::TimeOfTick(n)` after the start, so late frames never
  shift the schedule; `PacedByTopLayer` never sleeps and measures the frame on the monotonic clock.
- The event queue: 256 events in a `Core::FixedRingBuffer`, drained once per frame; a full queue drops and counts.
- Layer ownership: `std::unique_ptr` in the stack; a replaced layer detaches before its replacement attaches;
  shutdown detaches overlays, then layers, top-down.

## Does not own

- The window, input and their conversion into events (Runic::Window's window layer, WIN-1).
- Simulation order and ticks (Simulation, SIM-1): layer order never decides simulation results.
- Metrics per layer (Core's metrics registry, CORE-2, slice 3): no layer timing is exported yet.
- Configuration beyond `--quit-after` (Core, CORE-8).

## Allowed dependencies

Catalog row: Runic::Core (PUBLIC: `FrameTime`, `Result` and `FixedRingBuffer` appear in the public headers). On
Windows, the system's shell32 for the UTF-8 command line.

## Forbidden dependencies

Every other Runic module, Platform and Game code, Godot and any presentation library (the module is headless), any I/O
library.

## Threading and tick model

Everything runs on the thread that calls `Run` (or `RunFrame`): the main thread. Two calls are thread-safe:
`RequestStop` (also signal-safe) and `PostToMainThread` (any thread; `MainThreadQueue::Post`). Layers never block; a
large flow from another thread has its own queue (Core's `SpscQueue`), and the MainThreadQueue carries only occasional
work. Where the simulation ticks is the Simulation's (threading design P1: on the main thread in a server, on its own
thread in the editor and the `--local` client).

## Data ownership

The host owns the application, the event queue and the `LayerContext` it hands to layers; the application owns the
LayerStack, which owns the layers. A layer may keep the context for as long as it is attached.

## Integration points

- Executables: `CreateApplication`, `ApplicationSpec`, `Application::OnStopped`, `--quit-after`.
- Layers: `Layer`, `LayerContext` (`PostEvent`, `RequestStop`, `PostToMainThread`, `PushLayer`, `PushOverlay`,
  `PopLayer`, `ReplaceLayer`, `Command`, `FramesRun`, `ForEachLayer`).
- The development overlay (DEV-1, `Runic::DevOverlay`): in development builds it calls every layer's `OnDevUI`
  through `ForEachLayer`, inside its ImGui frame. `ForEachLayer` has a default that visits nothing, so a context
  without a stack (a test's) need not implement it; the host's visits the stack bottom-up, then the overlays.
- The CPU timeline (DEV-4, Core's `RUNIC_ZONE`): `RunFrame` marks its parts as zones, `Application.Frame` holding
  `Application.Update`, `Application.Render` and `Application.EndOfFrame`; they record when the main thread joined a
  timeline (the program's) and compile to nothing in a shipping build.
- Window (WIN-1): the window layer polls SDL3 in `OnBeginFrame` and posts `AppEvent`s; a window close becomes a
  `QuitRequestEvent`, which stops the host unless a layer handles it.
- Any thread: `ApplicationHost::PostToMainThread`, or the `MainThreadQueue` the host lends (`MainThread()`).
- Tests and hosts that own the loop: `ApplicationHost::Start`, `RunFrame` and `Shutdown`, and a `LoopClock`.

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| APP-1 | Entry point, Application, ApplicationHost, Layer, LayerStack with changes queued to the EndOfFrame, application events, loop policies, RunFrame; the Engine's RunicServer program on the entry point (fixed 60 Hz loop) | Layer order, events top-down until handled, updates bottom-up, push and pop at the EndOfFrame, no allocation per event; a task posted from a worker runs on the main thread at the next EndOfFrame (ThreadSanitizer clean); RunicServer starts and stops cleanly | **Implemented** (Phase A, slice 1): `RunicApplicationTests` (30 tests: v4's 21 and `MainThreadQueue.*`, the host's EndOfFrame drain, `OnBeginFrame` and text events; clean under ThreadSanitizer) and `programs.runic_server` |

## Future extensions

- Per-layer timings in the metrics registry (with CORE-2).
- Connection-state events (with the Network layer, slice 12).
- Settings beyond `--quit-after` from process configuration (CORE-8).
