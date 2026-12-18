# Engine/Programs/RunicEditor

The Engine's editor (RunicDocs › Standalone runtime and editor › The editor), an ImGui application on the Engine's
entry point. A composition root, not a module; never shipped.

| File | Holds | Since |
| --- | --- | --- |
| `Main.cpp` | The stack: the window layer (borderless, X11 first), the local world's simulation layer, its scene layer (the file and the frames), the presentation layer with the debug-shape extractor, the EditorUI shell with its panels (the project manager's among them), the check layer the CTests read; the flags; since slice 11 the Physics Panel (Runic::Inspector) | EDT-1, EDT-2 (slice 9), EDT-3 (slice 11) |
| `EditorPanels.hpp/.cpp` | The Viewport (the local world drawn into a render target the panel shows: the shapes of the newest RenderFrame, as RunicClient presents them), Log (the log's last lines) and About (the GPU, what the window system allowed, the layouts' folder) panels; since slice 11 the Viewport draws the local world's physics as the server sees it while the Physics Panel asks, and turns a click into a pick ray | EDT-1 (slice 9), EDT-3 (slice 11) |
| `LocalWorld.hpp/.cpp` | The local world (a simulation in the editor: eight named entities, three of them turned by a system), opened from and saved to a .runicscene with codecs for `WorldTransform` and the spin component, and its first docks, the Outliner and the Inspector (each component's name, description and text, as the ECS describes it for tools); since slice 11 the world runs physics, a body of each entity's shape at its place (kinematic for the spinners) | EDT-2, SCENE-1 (slice 9), EDT-3 (slice 11) |
| `TestProject/` | A project file the CTest opens; it asks for another Engine version on purpose | EDT-2 (slice 9) |
| `CMakeLists.txt` | The executable and its CTests: `programs.runic_editor` (SDL's offscreen driver), `programs.runic_editor_project` (a project opened at start), `programs.runic_editor_scene_save` and `_scene_open` (a scene written at exit, then opened) and `programs.runic_editor_viewports` (X11: a panel in its own OS window) | EDT-1, EDT-2 (slice 9) |

## Running it

```sh
./build/debug/bin/RunicEditor                     # the editor; the layout is saved per user when it closes
./build/debug/bin/RunicEditor --light             # the light theme; --theme <file.json> for a theme file
./build/debug/bin/RunicEditor --system-title-bar  # the window system's title bar instead of the editor's
./build/debug/bin/RunicEditor --float-panel       # moves About past the window's edge: its own OS window on X11
./build/debug/bin/RunicEditor --project <path>    # opens a project (its .runicproject, or the folder holding it)
./build/debug/bin/RunicEditor --scene <file>      # the local world from a .runicscene (a new file: the built-in world)
./build/debug/bin/RunicEditor --play              # the world runs from the start instead of waiting for Play
```

The tool strip under the title bar holds Play, Pause and Step for the editor's world: the simulation the Outliner,
Inspector, Physics panel and Viewport read. It opens paused after its first tick (the bodies exist, nothing moves);
Play runs it at 60 Hz, Pause holds it, Step runs one tick while paused, and the right end shows Running or Paused
with the tick. The world is a simulation inside the editor: there is no RunicServer or RunicClient process behind it
yet (play from the editor, slice 20 of RunicDocs' roadmap). Layout › Reset to the built-in layout docks every panel
again.

The Project panel opens a project through the system's file dialog (Open project..., or a typed path) and makes a
new one from the runic-mmo template (a name such as `MyGame` and a folder picked with Browse...; the game namespace,
`game` by default, sits under Advanced); opening a template instead of a project moves it into New. A project given
with `--project` brings its `World/Local.runicscene` when it has one; the title bar shows the project's name. The
recent projects are listed there. The Outliner lists the local world's entities; select one to see its components in
the Inspector (the spinners' angle changes as the world runs). Inspect › Physics lists the bodies near the Viewport's
camera with their properties; a click in the Viewport selects the body under it ("Select with a click", on by
default; off, Pick arms one click); "See what the server sees" draws the cooked collision over the world. The Log, the
Inspector's values, the Physics panel's values and About can be selected and copied (Ctrl+C, or "Copy all" on a right
click); the Log has Copy, Clear, Follow and a filter.
File › Save scene writes the world to the `--scene` file, or to `World/Local.runicscene` in the open project.

Drag a panel's tab out of the window to give it its own OS window (X11, XWayland included). The layout is saved as
"scene" in the user's folder (About shows where) when the editor closes, and Layout › Save as default saves it now.
