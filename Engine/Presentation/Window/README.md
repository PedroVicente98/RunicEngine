# Engine/Presentation/Window — Runic::Window

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): SDL3 windows, input and text input
with IME, gamepads, cursors, the Vulkan surface, the title bar's hit test; the window layer at the bottom of the
client stack. Group: Presentation · Headless: no · First package: WIN-1 (slice 1).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Runic::Application; SDL3 (private).

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `Window.hpp` (the window, text input, cursors, hit test, gamepad rumble, Vulkan surface) and `WindowLayer.hpp` (the window layer). No SDL types. | WIN-1 |
| [`Source/Platform/`](Source/Platform/README.md) | The window on SDL3: SDL's lifetime, polling, text input, cursors, the hit test, gamepads, the Vulkan surface. | WIN-1 |
| [`Source/Events/`](Source/Events/README.md) | SDL3 events into AppEvents. | WIN-1 |
| [`Source/Layer/`](Source/Layer/README.md) | The window layer. | WIN-1 |
| `Tests/` | `RunicWindowTests`: the event translation on SDL events, a real window on SDL's offscreen driver, the window layer windowed and headless. | WIN-1 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | WIN-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call; SDL3 private; the tests see SDL and `Source/`. | WIN-1 |
