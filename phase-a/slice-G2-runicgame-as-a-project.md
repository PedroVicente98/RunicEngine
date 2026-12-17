# G2 · RunicGame as a project

Package: GAME-1 ([RunicGame#7](https://github.com/PedroVicente98/RunicGame/issues/7)); slice issue
[RunicGame#57](https://github.com/PedroVicente98/RunicGame/issues/57). Done on 17 December 2026, on RunicGame's
`phase/a`, with one Engine commit on RunicEngine's `phase/a` (`f7b41a9`) and one RunicDocs commit on its local `main`
(`ee16830`).

## What was built

- **`RunicGame.runicproject`** (format 2, the runic-mmo template's shape) replaces v4's `runic.project.json`. It holds:
  - the Engine's version (`0.1.0`) and path (`../RunicEngine`);
  - the game's name and namespace (`game`);
  - the four modules and the RunicPlatform plugin;
  - the template's folders.

  RunicGame's CMake reads `engine.path` from it on every configure, and `-DRUNIC_ENGINE_DIR` still overrides it.
- **The template's folders:** `World/`, `Scripts/`, `UI/` and `Settings/`, each with its README. The RunicEditor saves
  the local world to `World/Local.runicscene`. `Data/`, `Services/` and `Deploy/` come with their first packages:
  their READMEs on the `layout` branch are v4's (Godot) and need rewriting by those packages.
- **RunicGame::Editor** (`Source/Editor/`), the game's editor module, adds the **RunicGame** panel. The panel lists the
  game's modules: Editor linked in, the other three planned.
- **The link** follows the owner's choice of 17 December 2026, "linked in, not loaded". The `editor` preset builds the
  Engine's RunicEditor in RunicGame's tree, and RunicGame's CMake links `RunicGame::Editor` into it whole.
- **The Engine side** (EDT-1, `f7b41a9`): EditorUI's editor extensions (`EditorExtensions.hpp`).
  - Code linked into the RunicEditor registers itself at static initialization (`RUNIC_EDITOR_EXTENSION`).
  - The RunicEditor runs every extension on its shell and logs the panels each added.
  - The Engine names no game code: a RunicEditor built in the Engine's tree has no RunicGame panel.
  - GMOD-1 (slice 29) replaces this with loaded game modules.
- **RunicDocs** (`ee16830`): the Game modules row `RunicGame::Editor` depends on Runic::EditorUI, so
  `checks.catalog_sync` allows the link.

## How to read and run it

Read in this order:
1. `RunicGame.runicproject`;
2. `CMakeLists.txt` (the project file read near the top; "The RunicEditor with the game's Editor module" near the end);
3. `Source/Editor/ARCHITECTURE.md`;
4. `Source/Editor/Source/Docks/GamePanel.cpp`;
5. the Engine's `Engine/Editor/EditorUI/Public/EditorExtensions.hpp`.

```sh
cd RunicGame
cmake --preset editor && cmake --build --preset editor && ctest --preset editor
./Build/editor/bin/RunicEditor --project RunicGame.runicproject   # the RunicGame panel is a tab beside the Inspector
```

![The RunicEditor built in RunicGame's tree, with the RunicGame panel](slice-G2-runicgame-as-a-project.png)

## Decisions

- **The extension point lives in EditorUI, not in the RunicEditor.** The RunicEditor is a program, and a game links
  only modules its catalog row allows. Registering at static initialization needs the whole-archive link, written once
  in RunicGame's CMake.
- **The panel is a tab beside the Inspector** (the right dock slot). The default layout selects the slot's first panel,
  so the Inspector stays in front.
- **The game's namespace is `game`.** The open question about projects with other namespaces is in the slice 9 note.

## Verification

| Build | Tests |
| --- | --- |
| RunicGame `editor` (debug, the RunicEditor with RunicGame::Editor) | 12: `RunicGameEditorTests` (2), `RunicGame.Editor` (the project opened with no Engine version mismatch, the extension added 1 panel, validation on and clean), the client and server checks, `checks.catalog_sync` against RunicDocs |
| RunicGame `debug`, `ci-gcc`, `ci-clang`, `release` | 9 each (no editor; RunicGame::Editor is off in these builds) |
| RunicGame `server-only` | 6 |
| RunicEngine `RunicEditorUITests` | 16 in the filtered run, with the new `EditorShell.ALinkedExtensionAddsItsPanelsToTheShell` |

Run by hand on X11 (both GPUs), with a fresh layout and with a saved one. The RunicGame panel is a tab beside the
Inspector, and the log shows `extension RunicGame added 1 panel(s)`.

The first second after start shows the editor's title bar over an empty window. This is startup: device creation,
the first pipelines and ImGui's settling frames. With the validation layer it lasts about 1.5 s on an idle machine,
and longer under load (6 s while a full build ran beside it). The RunicEditor built in the Engine's tree does the
same.
