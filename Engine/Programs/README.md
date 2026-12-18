# Engine/Programs

The executables the Engine owns (RunicDocs › Repositories, build targets and processes › Processes). They sit next to
the module groups but are not modules: no catalog row, no `Public/` folder. Each one is a composition root: it defines
`CreateApplication` for the Engine's entry point and stacks layers that modules supply.

| Program | What | Since |
| --- | --- | --- |
| [RunicServer](RunicServer/README.md) | The development server: the Engine's server layers on the fixed 60 Hz loop; loads a game's Shared and Server modules, or none for Engine slices; never shipped | APP-1 |
| [RunicClient](RunicClient/README.md) | The development client: loads a game's Shared and Client modules, or none for Engine slices; `--local` runs single-player; never shipped | Slice 0 (no window), WIN-1 (slice 1), the debug scene and the overlay (slice 5) |
| [RunicEditor](RunicEditor/README.md) | The editor in ImGui: the EditorUI shell with its panels; later every game module loaded, Play, the attach and the Platform area; never shipped | EDT-1 (slice 9) |
| [runic-cook](runic-cook/README.md) | Headless cooking: a project's `Content/` imported into `Build/Cache` (Runic::Importer), its `World/*.runicscene` cooked into `Build/Cooked` (Runic::Cooker); a plain command-line program; never shipped | COOK-1, IMP-1 (slice 12) |

## Planned programs

| Program | What | Since |
| --- | --- | --- |
| RunicBot | The client runtime without presentation, many bot sessions per process, for scale tests; never shipped | CLI-9 |

The game's shipping executables (`<Game>Server` and `<Game>Client`; in RunicGame, RunicGameServer and RunicGameClient)
are not here: they belong to the project and link the Engine and the game's modules together.

Programs are not modules, so the rule "one work package writes inside one module" would never let a package touch
them. The rule for programs (decided 2026-11-12): a package may also edit the Engine program that shows its result. A
program joins the build when its folder has a `CMakeLists.txt` ([`Engine/CMakeLists.txt`](../CMakeLists.txt) adds it:
RunicServer and RunicBot with `RUNIC_ENGINE_BUILD_PROGRAMS`, RunicClient also with presentation, the RunicEditor and
runic-cook with the tools).
