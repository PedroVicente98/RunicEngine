# Engine/Editor/ProjectManager — Runic::ProjectManager

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): the project manager: new
projects from templates, the .runicproject, recent projects. Group: Editor · Headless: never shipped · First package:
EDT-2 (slice 9).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): any Engine module; yyjson and Dear ImGui
(private).

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `ProjectFile.hpp`, `Project.hpp`, `ProjectPanel.hpp`. No library types. | EDT-2 |
| [`Source/Project/`](Source/Project/README.md) | The project file (yyjson), Open, New from a template, the recent projects. | EDT-2 |
| [`Source/Panels/`](Source/Panels/README.md) | The project manager's panel in ImGui. | EDT-2 |
| `Tests/` | `RunicProjectManagerTests`: the file and its errors, the version check, New from the real template, Open, the recent list, the panel in a headless shell. | EDT-2 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | EDT-2 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call; the Engine's version and source folder as compile definitions. | EDT-2 |

## Reading order

1. `Public/ProjectFile.hpp`, then `Source/Project/ProjectFile.cpp`: the file, its errors, the version check.
2. `Public/Project.hpp`, then `Source/Project/Project.cpp`: Open, New, the recent list.
3. `Source/Panels/ProjectPanel.cpp`: the panel.
