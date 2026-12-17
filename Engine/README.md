# Engine/

Every Engine module and every executable the Engine owns, as far as they have code: only the folders in use are here.
Code arrives package by package; the full list of modules, with what each will hold, is the catalog
(RunicDocs › Repositories, build targets and processes › Engine modules, and `cmake/RunicModuleCatalog.cmake`).

## Groups and modules

The number after each module is the Phase A slice that rebuilds or starts it (RunicDocs › Vertical-slice roadmap);
modules with code came from the preview of version 4 and are adjusted in their slices. A group is only a folder
(GameplayAPI also has an umbrella target); it has no code of its own.

| Group | Modules with code | Planned |
| --- | --- | --- |
| [Foundation](Foundation/README.md) | Math 0 · Core 1 · Application 1 · Events 7 · Content 12 · Assets 12 | — |
| [SimulationCore](SimulationCore/README.md) | Simulation 6 · ECS 7 · Spatial 7 · Physics 10 | Scene 9 · Streaming 24 |
| GameplayAPI | — | Gameplay · Combat · GameplayFlow · Quest |
| Scripting | — | Scripting |
| WorldSystems | — | Environment · Perception · Navigation · AI · Water |
| Networking | — | Network · Online · DistributedSimulation |
| [Presentation](Presentation/README.md) | Window 1 · Renderer 2 · DevOverlay 5 · Client 8 | Text · UI · Camera · Animation · Audio |
| [Tools](Tools/README.md) | Cooker 12 | Importer 12 · PCG |
| [Editor](Editor/README.md) | EditorUI 9 | ProjectManager 9 · Viewport · Inspector · AssetBrowser · Play · WorldTools · DataTools · AITools · AnimationTools · AttachDocks |
| Plugins | — | RunicPlatform |
| [Programs](Programs/README.md) | RunicServer · RunicClient · RunicEditor 9 | runic-cook 12 · RunicBot — executables, not modules |

## The shape of a module

```text
Engine/<Group>/<Module>/
├── README.md          the folder map: what each folder holds and which package fills it
├── ARCHITECTURE.md    the contract, written by the module's first package (contract session)
├── CMakeLists.txt     one runic_add_module(...) call, added by the first package
├── Public/            the only headers other modules may include, by their path under Public/
├── Source/<Subsystem>/  the implementation, one folder per subsystem; private to the module
└── Tests/             GoogleTest, one test executable per module
```

- **Public/** is flat, with one exception the architecture defines: `Core/Public/RenderData/` (namespace
  `Runic::RenderData`). Headers are included by their path under `Public/`: `#include "LayerStack.hpp"`,
  `#include "RenderData/RenderFrame.hpp"`.
- **Source/** holds `.cpp` files and the private headers only this module includes, one folder per subsystem.
  Namespace `Runic::<Module>`; `Runic::<Module>::Detail` for helpers several files of the module share; an unnamed
  namespace for helpers one file uses.
- **Extra targets** live in a folder named after the target, at the module's root, as their own include root:
  `SimulationCore/ECS/ECSNative/` (`Runic::ECSNative`, the opt-in door to native Flecs),
  `SimulationCore/Simulation/SimulationPort/` and `Networking/Network/NetworkTransport/` (header-only interface
  targets a plugin implements, Core types only).
- **Source/Boundary/** in a module derived from Godot: the only part of `Source/` that includes other modules'
  headers, in Runic types; where studying the module starts (RunicDocs › Godot-derived code).
- A module joins the build when its first package creates its folder (with its READMEs) and adds its
  `CMakeLists.txt`. [`CMakeLists.txt`](CMakeLists.txt) adds every catalogued module that has one (BUILD-2),
  its extra targets from their own `CMakeLists.txt`, the umbrella target of each group, and each program in
  `Programs/` that has one; no package edits it.

## Where things are not

- **`<Game>Server` and `<Game>Client`** belong to the game project (in RunicGame, `Source/GameServer` and
  `Source/GameClient`, RunicGameServer and RunicGameClient). They link the Engine and the game's modules together. The
  Engine's own RunicServer and RunicClient load a game's modules in development, or none for Engine slices; see
  [Programs](Programs/README.md).
- **The Platform** is reached only through the RunicPlatform plugin (Engine/Plugins/RunicPlatform/, from PPLG-1). The
  Engine core never depends on the Platform or the game.
- **Godot** is not a dependency: its code is copied once into the modules that derive from it, rewritten in Runic
  types, each file with Godot's MIT header and its origin (RunicDocs › Godot-derived code).

The architecture source of truth is the RunicDocs vault (RunicDocs › Architecture), the only place the architecture
is written; this layout follows its module catalog (Repositories, build targets and processes › Engine modules) and
work-package tables. The build helpers and checks are described in [cmake/README.md](../cmake/README.md).
