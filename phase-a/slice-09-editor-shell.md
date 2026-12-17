# Slice 9 · Editor shell

Packages: EDT-1 ([#214](https://github.com/PedroVicente98/RunicEngine/issues/214)), EDT-2
([#216](https://github.com/PedroVicente98/RunicEngine/issues/216)), CNT-1
([#29](https://github.com/PedroVicente98/RunicEngine/issues/29), moved here from slice 12), SCENE-1
([#215](https://github.com/PedroVicente98/RunicEngine/issues/215)). Slice issue
[#321](https://github.com/PedroVicente98/RunicEngine/issues/321). Done on 17 December 2026, on `phase/a`:

| Package | Commits |
| --- | --- |
| EDT-1 | `3eaf56d` contract, `2390bbc` code, `fe422a5` title bar and dock tabs; `1c10780` a render-graph fix it found (REN-1) |
| EDT-2 | `f7ea1e5` contract, `44dd724` code |
| CNT-1 | `f117714` reviewed and kept |
| SCENE-1 | `038cb81` contract, `530741a` code, `0cef74c` the Viewport draws the local world |

## What was built

The slice's kind is "Godot replaced": in v4 the editor was Godot's. Now the RunicEditor is the Engine's own program, in
ImGui.

- **EDT-1, the editor shell** (`Runic::EditorUI`):
  - ImGui's docking branch, driven by its SDL3 backend through a new native-event hook on the Window;
  - multi-viewport: a panel dragged out of the window becomes an OS window with its own swapchain (X11 and XWayland;
    Windows and macOS not run yet);
  - the editor's own title bar (menus, minimize, maximize, close), dragged through the Window's hit test;
  - a theme of 32 tokens, dark or light, or read from a JSON file;
  - Lucide icons (1.94.0, ISC) merged into the font;
  - the Panel API: ID, title, icon, menu entry, default dock slot;
  - named layouts saved per user, outside the project.
- **A render-graph fix found by EDT-1** (REN-1). With two screens drawn from one upload, only the first reader of a
  write got its barrier. Synchronization validation caught a read-after-write on the second window. Now every reader
  waits for the write. Godot 4.7.2's graph has the same gap.
- **EDT-2, the project model** (`Runic::ProjectManager`):
  - the `.runicproject` file: the Engine's version and path, the game's name, namespace and modules, plugins and
    folders; sections it does not read are kept on save;
  - a project that asks for another Engine version says so;
  - New, from the `runic-mmo` template (`Templates/runic-mmo`): the project file, a CMakeLists that reads
    `engine.path`, presets that write `compile_commands.json`, `go.work`, and VS Code tasks and settings;
  - Open, and the recent projects;
  - the Project panel.
- **The local world**: a simulation in the editor process with eight entities, three of them turned by a system. The
  Outliner lists them, the Inspector shows each component's name, description and text, and the Viewport draws them.
  They are extracted into a RenderFrame and presented as RunicClient does.
- **CNT-1** was built in v4's preview and matches v5. It moved into this slice because SCENE-1 needs it.
- **SCENE-1, scenes** (`Runic::Scene`):
  - the `.runicscene` format: a `runic-scene 1` line, header keys, `=== name (syntax) ===` sections kept as text, and
    the entities section in Flecs Script's shape, with a stable ID per entity;
  - components saved and read by codecs that their owner registers, until ECS-3 makes this generic;
  - the section registry;
  - instantiation into an ECS world and capture back.

  The RunicEditor opens its world from `--scene <file>` and saves it with File › Save scene.

![The RunicEditor: Outliner, Viewport with the local world, Inspector, Log](slice-09-editor-shell.png)

## How to read it

1. `Editor/EditorUI/Public/EditorPanel.hpp` and `EditorUILayer.hpp`, then `Source/Shell/EditorUILayer.cpp`.
2. `Editor/ProjectManager/Public/ProjectFile.hpp` and `Project.hpp`, then `Templates/runic-mmo/`.
3. `SimulationCore/Scene/Public/SceneFile.hpp` (the format) and `Scene.hpp`, then `Tests/SceneTests.cpp` (the Done
   when).
4. `Programs/RunicEditor/Main.cpp` (the stack), `LocalWorld.cpp` (the world, its codecs, the Outliner and Inspector),
   `EditorPanels.cpp` (Viewport, Log, About).

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/bin/RunicEditor                              # the editor; drag a tab out to get its own window (X11)
./build/debug/bin/RunicEditor --scene /tmp/Local.runicscene  # the world from a scene; File › Save scene writes it
```

The Project panel makes a new project (a name such as `MyGame`, a namespace, a parent folder) and opens it.

## Decisions taken in the slice

1. **Owner, 17 December 2026**:
   - CNT-1 moves from slice 12 to slice 9.
   - Components are saved by codecs until ECS-3.
   - G2 links the game's Editor module into the RunicEditor built in RunicGame's tree; loading and reloading modules
     stay with GMOD-1.

   RunicDocs `5b597ac` (local, not pushed).
2. **ImGui through its SDL3 backend.** The Window module gives the backend SDL's events and window handles without
   exposing SDL types. ImGui's renderer is the Engine's own, on the RenderDevice: every viewport is uploaded in one
   buffer per frame.
3. **Scenes are read by Scene's own reader**, in Flecs Script's syntax for entities and values. Flecs' parser would
   need reflection of every component, which comes with ECS-3. The files do not change when it does.
4. **Stable IDs are numbers.** `@id N` holds the ID, and `next_id` in the header means a deleted entity's ID is never
   reused.
5. **`engine.path` is relative** when the project and the Engine share a first folder (`../RunicEngine` for
   siblings), and absolute otherwise.
6. **In a default layout, panels that share a slot open on the first one the program added.**

## Open items

- **The project's namespace vs ContentId.** RunicDocs puts the game's namespace in the project file
  (`"namespace": "game"`). CNT-1 accepts only the `engine:` and `game:` namespaces. A project that picks another
  namespace in New (allowed today) could not use it in content IDs. Which should give way: ContentId, or the project
  file's field?
- RunicDocs' editor page still says GLFW; the Window is SDL3.
- DevOverlay and EditorUI each carry an ImGui renderer on the RenderDevice: one to share later.
- Multi-viewport and the title bar are untested on Windows and macOS.
- Lucide (1.94.0) and yyjson have no RunicDocs entry in the third-party list yet.

## Verification

| Preset | Tests |
| --- | --- |
| debug | 689 (GPU and validation required: the editor's CTests and on-screen tests ran) |
| ci-gcc | 689, no warning |
| ci-clang | 689, no warning (`-Werror`) |
| headless | 495 |
| asan, tsan | 447 each |
| shipping | 596 |

The editor's program tests:
- `programs.runic_editor`: offscreen, with the local world listed;
- `programs.runic_editor_project`: a project opened, its Engine version mismatch shown;
- `programs.runic_editor_scene_save` and `_scene_open`: a scene written, then opened;
- `programs.runic_editor_viewports`: X11, a panel in its own OS window.

All five run with the validation layer and report nothing. A project made from the template configured against this
checkout with `cmake --preset debug`.
