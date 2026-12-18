# Runic::Window — module contract

Group: Presentation · Headless: **no** · Target: `Runic::Window` (`runic_window`) · Packages: WIN-1

Source: RunicDocs › Architecture › Repositories, build targets and processes (Engine modules: Runic::Window); UI,
input and animation (Engine) (Input, Text input); Standalone runtime and editor (Engine) (Windows, docking and
multi-viewport; Title bar); Application and LayerStack (Engine); Decisions log (Window library, 10 December 2026: SDL3
replaces GLFW); Modules, work packages and the implementation contract (WIN-1). Status: **WIN-1 implemented** (Phase A,
slice 1). The folder map is [README.md](README.md); the package is
[RunicEngine#202](https://github.com/PedroVicente98/RunicEngine/issues/202).

## Purpose

The OS window and everything that arrives through it, on SDL3: windows, keyboard and mouse input, text input with an
input method's composition (needed for Chinese at launch), gamepads with rumble, cursors, the hit test the editor's
borderless title bar uses, and the Vulkan surface the Renderer presents to. The window layer sits at the bottom of a
client's stack and turns the window system's events into AppEvents at the start of each frame.

## Public API

Namespace `Runic::Window`. No SDL type appears in a public header: the Vulkan instance and surface cross as opaque
handles (`VulkanInstanceHandle`, a pointer; `VulkanSurfaceHandle`, 64 bits), gamepads as the device IDs of the gamepad
events, keys as SDL's scancode and keycode values in `AppEvent`'s plain integers. The editor's addition (EDT-1, Phase
A's slice 9) crosses SDL's own window and event the same way, as opaque values (`NativeWindowHandle`, `NativeEvent`),
for the RunicEditor's ImGui platform backend, which needs SDL's and opens its viewports' windows itself.

| Header | Holds |
| --- | --- |
| `Window.hpp` | `WindowSpec` (title, size, resizable, borderless, Vulkan, `VideoDriverPreference`), `kDefaultWidth`, `kDefaultHeight`, `PixelSize`, `TextInputArea`, `CursorShape`, `HitTestResult` and `HitTest`, `EventSink`, `VulkanInstanceHandle`, `VulkanSurfaceHandle`, `NativeWindowHandle`, `NativeEvent`, `NativeEventHook` (EDT-1), and `Window`: `Create`, `Adopt` (EDT-1: another library's window, never closed here), `PollEvents`, `SetNativeEventHook` and `NativeHandle` (EDT-1), `DrawableSize`, `VideoDriverName`, `SetTitle`, `StartTextInput`, `SetTextInputArea`, `StopTextInput`, `IsTextInputActive`, `SetCursor`, `SetCursorVisible`, `SetHitTest`, `Minimize`, `ToggleMaximized` and `IsMaximized` (EDT-1: the editor's title bar buttons), `RumbleGamepad`, `RequiredVulkanInstanceExtensions`, `CreateVulkanSurface` |
| `Window.hpp` (18 December 2026, the owner's usability pass) | `IconImage` and `Window::SetIcon` (the window's icon from RGBA8 pixels); `Window::SetMouseCaptured`, `IsMouseCaptured` (the cursor held in the window, relative moves: a first-person camera); `FileDialogKind` (`OpenFile`, `OpenFolder`, `SaveFile`), `FileDialogFilter`, `FileDialogSpec`, `FileDialogResult`, `FileDialogCallback` and `Window::ShowFileDialog` (the system's dialog over the window; it answers once, on any thread). SDL's dialog subsystem is on in the SDL build for it |
| `WindowLayer.hpp` | `WindowLayerSpec` (the window, headless), `kHeadlessFlag` (`--headless`) and `WindowLayer` (`GetWindow`, `IsHeadless`) |

## Owns

- SDL's lifetime: the first `Window` starts SDL's video and gamepad subsystems, the last one shuts SDL down. A headless
  window layer never starts SDL.
- The translation of SDL3 events into AppEvents (`Source/Events/`): keys keep both codes (the scancode is the physical
  key, the keycode what it types in the current layout); committed text and the input method's composition arrive as
  separate events (`TextInputEvent`, `TextEditingEvent`), committed text longer than one event split between UTF-8
  characters and a composition longer than one event cut at a character; a window's close request and SDL's quit
  become a `QuitRequestEvent`; resizes are in pixels (`SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`); gamepad axes are scaled
  to −1..1 (sticks) and 0..1 (triggers). Events of another window are ignored.
- Gamepads: opened when SDL reports them, closed when they leave or with the window; each connection is a
  `GamepadDeviceEvent` with the pad's kind (Xbox, PlayStation, Nintendo Switch, standard).
- The input-method hint: the input method draws its candidate list, the UI draws the composition inline from
  `TextEditingEvent` (`SDL_HINT_IME_IMPLEMENTED_UI` = `composition`).
- The video driver choice on Linux: SDL's default (native Wayland first) for clients; `X11First` for the editor, so
  ImGui's SDL3 backend can create viewports under XWayland.

## Does not own

- What the events mean: input mapping and actions (CLI-2, slice 10), the UI's focus and text fields (UI), the
  editor's title bar drawing (EDT-1, slice 9).
- The Vulkan instance, device and swapchain (Renderer, REN-1); the Renderer destroys the surface it asked for.
- Gyro and touchpad events, which SDL is built for: they join with the package that maps them (CLI-10).
- Several windows' event routing beyond ignoring other windows' events; the editor's viewports are ImGui's SDL3
  backend's (DEV-1, EDT-1).

## Allowed dependencies

Catalog row: Runic::Application (and through it Core and Math). Third party: SDL 3.4.22 (`sdl3`, private), built
static with only the subsystems the Engine uses (video, joystick, gamepad, haptic, HIDAPI, sensor; audio, the 2D
renderer, the GPU API, camera, power, dialogs and the tray off; Vulkan on, OpenGL off; on Linux X11 and Wayland
loaded at run time, D-Bus and IBus on).

## Forbidden dependencies

Every other Runic module, Platform and Game code. A headless target never reaches this module (the configure-time
headless check).

## Threading and tick model

Main thread only: SDL requires windows and their events on the thread that started SDL. `PollEvents` never blocks;
the window layer calls it from `OnBeginFrame`, so the frame's input is dispatched in the same frame. The hit test is
called by SDL on the main thread while it processes events. A Vulkan surface may be used by the Renderer's own thread
once created (threading design P2: the render thread arrives with REN-5).

## Data ownership

A `Window` owns its SDL window, its cursors and the gamepads it opened. The window layer owns its `Window` from
attach to detach. The `HitTest` function is owned by the window and called until it is replaced or the window closes.

## Integration points

- Clients (RunicClient, `<Game>Client`) push a `WindowLayer` first; `--headless` opens no window.
- The Renderer (REN-1) reads `RequiredVulkanInstanceExtensions`, calls `CreateVulkanSurface` with its instance and
  sizes its swapchain from `DrawableSize` and `WindowResizeEvent`.
- The UI (text fields) calls `StartTextInput`, `SetTextInputArea` and `StopTextInput`; input mapping reads key,
  mouse and gamepad AppEvents.
- The editor (EDT-1) opens a borderless window with `X11First` and sets a `HitTest` for its title bar.

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| WIN-1 | Runic::Window on SDL3: windows, the Vulkan surface, input, text input with IME, gamepads and cursors, turned into AppEvents by the window layer; the hit test; headless mode; RunicClient on the window layer | RunicClient opens a window, receives key, text and resize events as AppEvents and exits cleanly; with text input on, an input method's composition and its committed text arrive as separate events; a headless run opens no window | **Implemented** (Phase A, slice 1): `RunicWindowTests` (14 tests: `EventTranslation.*` on SDL events, `OffscreenWindow.*` on SDL's offscreen driver, `WindowLayer.*`), `programs.runic_client` (offscreen) and `programs.runic_client_headless`; checked by hand on Wayland and X11 |

## Future extensions

- Gyro and touchpad events (CLI-10).
- Several windows for the editor's viewports, with event routing per window (EDT-1, with ImGui's SDL3 backend).
- Fullscreen and display modes, when the client's settings need them.
- The title bar's behavior on the main Wayland compositors, checked in EDT-1's contract.
