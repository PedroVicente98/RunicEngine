# Engine/Presentation/DevOverlay — Runic::DevOverlay

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): the ImGui overlay, its pages, the
console and the CPU trace; development builds only. Group: Presentation · Headless: no · First package: DEV-1
(slice 5).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Runic::Application, Runic::Window,
Runic::Renderer; Dear ImGui (private). The row is `DEVELOPMENT`: a shipping build (`RUNIC_ENGINE_DEVELOPMENT` off)
leaves the module out, and configure fails when an executable reaches it or ImGui.

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `DevOverlayLayer.hpp`: the overlay layer, its spec and keys, what its last frame drew. No ImGui types. | DEV-1 |
| [`Source/Overlay/`](Source/Overlay/README.md) | The layer, ImGui's renderer on the RenderDevice, AppEvents into ImGui's input. | DEV-1 |
| [`Source/Shaders/`](Source/Shaders/README.md) | The overlay's shader, baked at build time. | DEV-1 |
| `Tests/` | `RunicDevOverlayTests`: OnDevUI, the keys and the mouse without a GPU; drawing on SDL's offscreen window with the validation layer. | DEV-1 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | DEV-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call; ImGui private; the shader bake; the tests see Runic::Window. | DEV-1 |

## Reading order

1. `Public/DevOverlayLayer.hpp`: what a program pushes and calls.
2. `Source/Overlay/DevOverlayLayer.cpp`: the frame (the page, then every layer's OnDevUI) and the keys.
3. `Source/Overlay/ImGuiInput.cpp`: AppEvents into ImGui.
4. `Source/Overlay/ImGuiRenderer.cpp`: ImGui's textures and draw lists on the RenderDevice.
