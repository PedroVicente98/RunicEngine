# Engine/Editor/EditorUI — Runic::EditorUI

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): the RunicEditor's shell in ImGui:
docking, multi-viewport, dock spaces, the theme, the Panel API. Group: Editor · Headless: never shipped · First
package: EDT-1 (slice 9).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): any Engine module; Dear ImGui and its
SDL3 backend, SDL3, yyjson, the Lucide icon font and the Inter and JetBrains Mono text fonts (private).

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `EditorTheme.hpp`, `EditorIcons.hpp`, `EditorPanel.hpp`, `DockLayouts.hpp`, `EditorUILayer.hpp`, `EditorExtensions.hpp`. No library types. | EDT-1 |
| [`Source/Theme/`](Source/Theme/README.md) | The theme's tokens, ImGui's two styles, the theme file, the theme into ImGui's style. | EDT-1 |
| [`Source/Shell/`](Source/Shell/README.md) | The shell layer (the frame, the title bar, the dock space, the viewports' screens), the panel registry, the layout store. | EDT-1 |
| [`Source/Backend/`](Source/Backend/README.md) | ImGui's renderer on the RenderDevice, for every viewport of a frame. | EDT-1 |
| [`Source/Shaders/`](Source/Shaders/README.md) | The editor's ImGui shader, baked at build time. | EDT-1 |
| `Tests/` | `RunicEditorUITests`: the theme, the panels and the layouts without a window; the shell on SDL's offscreen window with the validation layer. | EDT-1 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | EDT-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call; the third parties private; the shader bake. | EDT-1 |

## Reading order

1. `Public/EditorPanel.hpp` and `Public/EditorUILayer.hpp`: what a panel and a program see.
2. `Public/EditorTheme.hpp`, then `Source/Theme/EditorTheme.cpp`: the tokens, the file and how the theme reaches
   every panel (`Detail::ApplyTheme`).
3. `Source/Shell/EditorUILayer.cpp`: attach (the device, the SDL3 backend through the native hook, multi-viewport,
   the hit test), the frame (title bar, dock space, panels, the upload), the draw of every screen, detach.
4. `Source/Backend/ImGuiDeviceRenderer.cpp`: ImGui's textures and every viewport's draw lists on the device.
5. `Tests/EditorUITests.cpp`, `Tests/EditorOnScreenTests.cpp`: the Done when, test by test.
