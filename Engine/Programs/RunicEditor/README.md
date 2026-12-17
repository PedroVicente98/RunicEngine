# Engine/Programs/RunicEditor

The Engine's editor (RunicDocs › Standalone runtime and editor › The editor), an ImGui application on the Engine's
entry point. A composition root, not a module; never shipped.

| File | Holds | Since |
| --- | --- | --- |
| `Main.cpp` | The stack: the window layer (borderless, X11 first), the EditorUI shell, the check layer the CTests read; the flags | EDT-1 (slice 9) |
| `EditorPanels.hpp/.cpp` | The Viewport (a scene drawn into a render target the panel shows), Log (the log's last lines) and About (the GPU, what the window system allowed, the layouts' folder) panels | EDT-1 (slice 9) |
| `CMakeLists.txt` | The executable and its CTests: `programs.runic_editor` (SDL's offscreen driver) and `programs.runic_editor_viewports` (X11: a panel in its own OS window) | EDT-1 (slice 9) |

## Running it

```sh
./build/debug/bin/RunicEditor                     # the editor; the layout is saved per user when it closes
./build/debug/bin/RunicEditor --light             # the light theme; --theme <file.json> for a theme file
./build/debug/bin/RunicEditor --system-title-bar  # the window system's title bar instead of the editor's
./build/debug/bin/RunicEditor --float-panel       # moves About past the window's edge: its own OS window on X11
```

Drag a panel's tab out of the window to give it its own OS window (X11, XWayland included). The layout is saved as
"scene" in the user's folder (About shows where) when the editor closes, and Layout › Save as default saves it now.
