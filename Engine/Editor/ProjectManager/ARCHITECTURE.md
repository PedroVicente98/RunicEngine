# Runic::ProjectManager — module contract

Group: Editor · Target: `Runic::ProjectManager` · Headless: never shipped · First package: EDT-2 (slice 9).

Sources (RunicDocs): Standalone runtime and editor › The editor and › From creating a project to shipping a patch
(step 1); Engine, Platform and the game project (the project file); Repositories, build targets and processes ›
Engine modules (the row); Modules, work packages and the implementation contract (EDT-2).

## Purpose

A game is a project the RunicEditor opens. This module owns the project model: the `.runicproject` file (the
Engine's version and path, the game's name, namespace and modules, the plugins it enables, its folders), New from a
template (`Templates/runic-mmo/` in the Engine), Open, the Engine version check, the recent projects, and the project
manager's panel in the EditorUI shell.

## Public API

| Header | Holds |
| --- | --- |
| `ProjectFile.hpp` | `ProjectFile` and its keys; `ParseProjectFile` (errors name the key: `engine.version: not a string`) and `WriteProjectFile` (keeps every section it does not read, so a later package's section survives a save); `EngineVersion` (major.minor.patch, compared), `CurrentEngineVersion()` (the root project's version), `CheckEngine` (a mismatch says which Engine the project asks for and which this is). `kProjectFormat` 2; a newer format is refused. |
| `Project.hpp` | `Project` (file, root, data, Engine check); `OpenProject` (a file, or the folder holding one); `NewProjectSpec` and `CreateProject` (copies the template with `@RUNIC_GAME_NAME@`, `@RUNIC_GAME_NAMESPACE@`, `@RUNIC_ENGINE_PATH@` and `@RUNIC_ENGINE_VERSION@` replaced, renames `template.runicproject`, makes every folder with a `.gitkeep`; refuses a bad name or namespace, a used folder or a missing template before writing anything); `EngineFolder()` and `EngineTemplatesFolder()`; `RecentProjects` (the newest first, at most 10, missing files dropped). |
| `ProjectPanel.hpp` | `ProjectPanel`, the panel `engine:project` (docked left): the open project, Open by path, the recent list, New from runic-mmo; `Open` and `Create` for programs and tests; a callback when a project opens. |
| `Project.hpp`, `ProjectPanel.hpp` (18 December 2026) | `IsProjectTemplate` (a template opened as a project fails with "is a project template" instead of a version error); `kDefaultGameNamespace` ("game", `NewProjectSpec`'s default); `ProjectPanel::SetFileDialogs` (Open project... and Browse... in the system's dialog). The panel's New section takes the template that was opened, keeps the namespace under Advanced, and its project values can be selected and copied |

No library type appears in a public header (yyjson and ImGui are private).

## Owns

- The `.runicproject` format, its reader and writer, and the Engine version check.
- New and Open, the recent projects list (a JSON file whose place the program chooses).
- The project manager's panel.

## Does not own

- The template's contents: `Templates/runic-mmo/` at the Engine's root (its README lists them).
- Loading a project's game modules (GMOD-1, slice 29), building them, or the IDE: the template carries
  `CMakePresets.json` (which writes `compile_commands.json`), `go.work` and the VS Code tasks and settings, and the IDE
  runs them.
- The local world and its docks: the RunicEditor program composes them from the Simulation and ECS modules until the
  Inspector module (with ECS-3's field descriptions) takes them over.

## Allowed dependencies

Core, EditorUI (its panel API); yyjson and Dear ImGui, private. The catalog row allows any Engine module (an editor
module).

## Forbidden dependencies

Anything shipped never links it: it is an Editor module (never in a headless or shipping build's runtime). No
RunicPlatform or RunicGame code.

## Threading and tick model

The panel runs on the editor's main thread inside the shell's frame. New and Open are synchronous file operations
on that thread (a template is a few small files).

## Data ownership

`ProjectFile` is plain data. The panel owns the open `Project` and the recent list's path; the recent file is
rewritten on each open.

## Integration points

- The RunicEditor adds the panel and opens `--project <file|folder>` at start.
- `RUNIC_ENGINE_VERSION` and `RUNIC_ENGINE_SOURCE_DIR` come from the Engine's root project at build time: a new
  project's `engine.path` points back at the checkout that made it, relative when the two share a first folder below
  the root (`../RunicEngine` for siblings), absolute otherwise.
- The template's `CMakeLists.txt` reads `engine.path` from the project file on every configure
  (`-DRUNIC_ENGINE_DIR` overrides it).

## Work packages

| Package | Status | Done when |
| --- | --- | --- |
| EDT-2 | Implemented (slice 9): `RunicProjectManagerTests` (10) and the CTests `programs.runic_editor` (the local world: 8 entities listed) and `programs.runic_editor_project` (a project opened at start, its Engine mismatch shown) | The editor creates and opens a project and inspects entities of a local world; a project that asks for another Engine version says so |

## Future extensions

- More templates (the Launcher's, with the Launcher).
- A file dialog for Open and New (the panel takes typed paths).
- Opening a project loads its game modules (GMOD-1).
