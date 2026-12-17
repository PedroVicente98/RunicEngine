# Engine/SimulationCore/Scene — Runic::Scene

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): .runicscene and .runicprefab files,
the section registry, instantiation into an ECS world, stable IDs. Group: Simulation core · Headless: yes · First
package: SCENE-1 (slice 9).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Core, Content, ECS.

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `SceneValue.hpp`, `SceneFile.hpp`, `SceneCodecs.hpp`, `SceneSections.hpp`, `Scene.hpp`. No library types. | SCENE-1 |
| [`Source/Format/`](Source/Format/README.md) | The value syntax and the scene file: reading, writing, validation. | SCENE-1 |
| [`Source/Instantiation/`](Source/Instantiation/README.md) | A scene into a world and a world into a scene; the codec and section registries. | SCENE-1 |
| `Tests/` | `RunicSceneTests`: values, the Done when (same file back, the copy simulates the same, unknown sections kept), stable IDs, sections, problems. | SCENE-1 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | SCENE-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call. | SCENE-1 |

## Reading order

1. `Public/SceneFile.hpp` (the format, with an example), then `Public/Scene.hpp`.
2. `Tests/SceneTests.cpp`: the Done when, test by test.
3. `Source/Format/SceneFile.cpp`, then `Source/Instantiation/Scene.cpp`.
