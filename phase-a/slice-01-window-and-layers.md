# Slice 1 · Window and layers

Packages: CORE-1 ([#9](https://github.com/PedroVicente98/RunicEngine/issues/9)), APP-1
([#8](https://github.com/PedroVicente98/RunicEngine/issues/8)), WIN-1
([#202](https://github.com/PedroVicente98/RunicEngine/issues/202)). Slice issue
[#315](https://github.com/PedroVicente98/RunicEngine/issues/315). Done on 10 December 2026, on `phase/a`.

Before the slice: the owner moved the window library from GLFW to SDL3 (RunicDocs branch `docs/window-sdl3`,
78eab40, for typing Chinese through an input method). GLFW was never linked, so `a0bc48e` (and the same commit in
RunicPlatform and RunicGame) only renamed it out of the rules, the public-header scan, the build fixtures and the docs.

## What was built

- **An SDL3 window opens from RunicClient.** `RunicClient` pushes the window layer at the bottom of its stack and an
  event log layer above it, which logs every key (scancode and keycode), text, composition, resize, focus and gamepad
  event. `--headless` opens no window, and `--text-input` turns text input on over the whole window.
- **Runic::Window (WIN-1).** This is a new module on SDL 3.4.22, pinned with its SHA-256 and built static with only
  video, gamepad, haptic, HIDAPI and sensor.
  - Windows report their drawable size in pixels.
  - Text input: SDL's input-method hint is set so the input method draws its candidate list and the UI draws the
    composition inline. Composition and committed text arrive as separate events.
  - Cursors, gamepads (opened on connection, with their kind) and rumble.
  - The hit test for a borderless title bar.
  - Vulkan: the instance extensions and the surface, both as opaque handles.
  - No SDL type appears in a public header.
- **The MainThreadQueue (APP-1).**
  - `PostToMainThread` from any thread (on `LayerContext` and on `ApplicationHost`).
  - The queue drains at the EndOfFrame, after the layer changes, and runs only the tasks queued when the drain
    started.
  - It is bounded and never blocks: a full queue refuses the task with an error and counts the refusal.
  - New `Layer::OnBeginFrame` (bottom-up, before the events), so the window's input is dispatched in the same frame.
  - New AppEvents: text input, text editing, gamepad device, button and axis events, and the key's scancode. Text is
    stored inline, so posting an event never allocates.
- **The thread-crossing primitives (CORE-1).**
  - `Task`: a move-only callable stored inline in 64 bytes. A larger callable does not compile, so posting never
    allocates.
  - `SpscQueue` and `MpscQueue` (Vyukov's bounded queue), each with a test with real threads run under
    ThreadSanitizer.
  - Core's contract gained the concurrency note: the six forms of RunicDocs › Concurrency and names.
- **The threading design** ([artifact](https://claude.ai/artifact/9L5boejesQHAZUvBA7Lef5), version 2) came before the
  MainThreadQueue's contract. It covers every thread of the Engine and the Platform, five game operations end to end
  and the directional diagram.

## How the code is organized

| Where | What |
| --- | --- |
| `Engine/Foundation/Core/Public/{Task,SpscQueue,MpscQueue,CacheLine}.hpp` | The primitives (header-only) |
| `Engine/Foundation/Core/Tests/ConcurrencyTests.cpp` | Their tests (10) |
| `Engine/Foundation/Application/Public/MainThreadQueue.hpp`, `Source/MainThread/` | The MainThreadQueue |
| `Engine/Foundation/Application/Source/Host/ApplicationHost.cpp` | The frame: begin frame, events, update, render, EndOfFrame (layer changes, then tasks) |
| `Engine/Presentation/Window/Public/{Window,WindowLayer}.hpp` | Window's API |
| `Engine/Presentation/Window/Source/Events/EventTranslation.cpp` | SDL events into AppEvents |
| `Engine/Presentation/Window/Source/Platform/SdlWindow.cpp` | The window on SDL3 |
| `Engine/Programs/RunicClient/Main.cpp` | The client on the window layer |

## How to read it

1. `Core/ARCHITECTURE.md` › Concurrency note.
2. `Application/Public/MainThreadQueue.hpp`, then `ApplicationHost::RunFrame`.
3. `Window/Public/Window.hpp`, then `EventTranslation.cpp`.
4. The tests that pin the behavior:
   - `Window/Tests/EventTranslationTests.cpp`: `CompositionAndCommittedTextArriveAsSeparateEvents` and the AZERTY
     key test.
   - `Application/Tests/MainThreadQueueTests.cpp`.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug   # 514 tests
./build/debug/bin/RunicClient                      # a window; close it to exit
./build/debug/bin/RunicClient --text-input         # type with an input method: composition and text are logged
./build/debug/bin/RunicClient --headless --quit-after 10
SDL_VIDEO_DRIVER=x11 ./build/debug/bin/RunicClient # X11 (XWayland) instead of native Wayland
```

## Decisions taken in the slice

1. **The threading design's P1, P2 and P4 are adopted provisionally.** The owner asked for the phase to run without
   stopping, so the recommendations are in force until the review at the end of Phase A:
   - P1: the tick runs on its own thread in the editor and `--local`, and on the main thread in a server.
   - P2: render stays on the main thread until REN-5.
   - P4: `Post` never blocks; a full queue returns an error.

   Changing any of them stays inside Application or Renderer.
2. **`Layer::OnBeginFrame`** is an interface addition to APP-1. Without it, the window layer's events would wait one
   frame. The test doubles of `LayerContext` in Simulation and Client gained `PostToMainThread`.
3. **Text in events is stored inline, 64 bytes.** Committed text is split between UTF-8 characters; a composition
   longer than that is cut at a character, which covers the usual Chinese composition.
4. **SDL's offscreen driver runs the window tests and the program check**, so CI needs no display. Real windows were
   checked by hand on Wayland and X11.
5. **Gyro and touchpad events are not translated yet.** SDL is built for them; they come with CLI-10.

## Open items for the owner

- **SDL3 change in RunicDocs.** Your branch `docs/window-sdl3` is not merged into `main`. My local RunicDocs `main`
  (52a937b) also rewrote the Engine modules table, so the Window row will conflict when you merge.
  - `c6ffe6f` (local) already puts the SDL3 wording into my table.
  - Keep that wording when you resolve the conflict.
- **The threading design's P1, P2 and P4:** provisional; see decision 1.

## Hours

About 3 hours:

| Work | Time |
| --- | --- |
| GLFW → SDL3 cleanup | 0.3 h |
| Threading page, version 2 | 0.2 h |
| CORE-1 primitives | 0.7 h |
| APP-1 | 0.8 h |
| WIN-1 and RunicClient | 1 h |
