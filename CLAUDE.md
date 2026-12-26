# CLAUDE.md — RunicEngine

RunicEngine is the public (MIT) C++20 engine of a three-repository project:

- **RunicEngine** (this repo) — a standalone engine: the runtime (modules in the groups Foundation, Simulation core,
  GameplayAPI, Scripting, World systems, Networking, Presentation, Tools and Editor), the entry point and layers, the
  RunicEditor in ImGui, the development programs (RunicServer, RunicClient, RunicBot, runic-cook), the Importer and
  the Cooker, and the RunicPlatform plugin. It uses Flecs (ECS) and Jolt (physics). Godot's rendering, text,
  audio and animation code is copied once and rewritten in Runic types, one to one (base: Godot 4.8-stable, 6b1d992;
  Phase A came from 4.7.2-stable); Godot itself is never built or linked.
- **RunicPlatform** (`../RunicPlatform`, MIT) — the online backend that puts a game at scale: contracts, the Go SDK,
  the C++ client SDK, core services, building blocks, the Control API and console, infrastructure. It includes no
  Engine header; the Engine's RunicPlatform plugin talks to it.
- **RunicGame** (`../RunicGame`, proprietary) — the MMORPG, a project the RunicEditor opens: all concrete game rules,
  content, the game's modules and its shipping executables.

The source of truth is the Technical Architecture, version 5 (RunicEngine — Technical Architecture), kept in the
RunicDocs vault (`../RunicDocs/content/Architecture/`). RunicDocs is the only place the architecture and the
development plan are written: this repository keeps no copy of them (decided 2026-11-12). RunicDocs is edited on
GitHub, so run `git -C ../RunicDocs pull` before reading it; the local clone can lag. When RunicDocs and anything here
disagree, RunicDocs wins: report the difference. This repository's own documents sit next to the code: each module's
`README.md` and `ARCHITECTURE.md`, `Engine/README.md`, `cmake/README.md` and this file. Phase A's slice notes are in
`phase-a/`. **Phase B runs on the branch `phase/b`:** its state, open items and slice notes are in `phase-b/`, and
RunicDocs › Architecture › Continuous development (Engine) says how the run works.

## Read before changing anything

1. The module you are working on: `Engine/<Group>/<Module>/README.md` (its folders and the package that fills each
   one) and its `ARCHITECTURE.md` once the module has one.
2. The RunicDocs notes that README lists under Sources, and the module's row in RunicDocs › Architecture ›
   Repositories, build targets and processes › Engine modules.
3. RunicDocs › Architecture › Modules, work packages and the implementation contract — the package (write scope,
   Done when, Needs, slice), the module contract and the Building with Claude Code cycle; RunicDocs › Development ›
   the slice note for the package's slice.
4. `Engine/README.md` (the folder map) and `cmake/README.md` (the build helpers and checks).

## Hard rules

- **One work package = one module.** Write only inside that module's folder, its CMake target and its docs. If
  another module needs a change, stop and report the interface change instead of making it. Packages are built in
  the slice pipeline (RunicDocs › Modules, work packages and the implementation contract › Building with Claude
  Code); a package's commits name the package (`CORE-1: …`).
- **Contract first.** The module's `ARCHITECTURE.md`, the public headers and the acceptance tests are written (and,
  outside a phase run, approved) before any `Source/` code. Implement **Stage A only**: what the tests need, no
  speculative features, no placeholders in other modules. **Exception: modules ported from Godot** (next rule).
- **Ports are one to one** (decided by the owner on 2026-12-26; RunicDocs › Godot-derived code › One to one). Read each
  Godot file whole and port all of it: the scope is Godot's file, not what the first test needs, and a simplified
  stand-in is not a port. What is missing is a row of RunicDocs' Godot parity table with its reason, and only the owner
  excludes a technique. RunicDocs' Godot port map lists every file and where it goes.
- **Link only the module's allowed dependencies** (the Depends on column is a ceiling). A package's Needs orders
  merges; it never grants a link. Third-party libraries are PRIVATE except the approved public-header exceptions
  below (GLM is a PUBLIC dependency of Math).
- **Header paths are unique.** Headers are included by their path under `Public/`, and configure fails when two
  modules (or interface targets) of the three repositories export the same path, case ignored: name files after
  what they hold (`PhysicsWorld.hpp`), or put them under a folder the architecture defines.
- **Public headers carry no library types** (Flecs, Jolt, SDL, Vulkan, RmlUi, ImGui, BehaviorTree.CPP, Detour,
  GameNetworkingSockets). Exactly two exceptions are approved: GLM types under Runic names in Math, and
  BehaviorTree.CPP node base types for Game custom AI nodes. Flecs has none: modules use the Runic API, and the Flecs
  world is reachable only through the opt-in `Runic::ECSNative` target (discouraged). Record a used exception in the
  module's `ARCHITECTURE.md`.
- **Code derived from Godot** (RunicDocs › Godot-derived code): the algorithms and structure stay; every interaction
  with the rest of the Engine is in Runic types, through the module's `Source/Boundary/` and `Public/` (Core and Math
  are the exception). Every derived file carries Godot's MIT header and its line of origin. Third-party code is never
  edited: only Godot's is copied and rewritten. Presentation reads only the extracted RenderFrame, never Flecs, Jolt or
  domain modules.
- **Headless modules** never link Window, Renderer, Text, UI, Audio, Animation, Camera, DevOverlay, ImGui, SDL,
  Vulkan or editor code; the configure-time headless check fails the build if they do.
- **Folders.** A package creates the folders it fills (`Engine/<Group>/<Module>/` with `Public/`,
  `Source/<Subsystem>/`, `Tests/`; `Engine/Programs/` for the Engine's executables), each with a README naming what it
  holds and the package that fills it; a module's first package adds its `CMakeLists.txt` and `ARCHITECTURE.md`, and
  the build picks the module up from the catalog (never edit `Engine/CMakeLists.txt` or another shared CMake file to
  add one). PascalCase for what the architecture defines, lowercase for repository plumbing (`cmake/`, `docs/`,
  `external/`, `scripts/`, `tests/`, `build/`). Never two folders that differ only by case. Third-party code lives in
  `external/` as pinned downloads (no submodules). The `layout` branch predates version 5 and is frozen; a new one
  follows Phase A.
- **Programs are composition roots, not modules.** A package may also edit the Engine program that shows its result
  (`Engine/Programs/`: RunicServer, RunicClient, RunicBot, the RunicEditor, runic-cook), and nothing else outside its
  module. A program joins the build when its folder has a `CMakeLists.txt`.
- **Code visibility.** `Public/` headers, namespace `Runic::<Module>`: the module's API. Headers in
  `Source/<Subsystem>/`, namespace `Runic::<Module>::Detail` when several files of the module share them: private to
  the module. An unnamed namespace for helpers one `.cpp` uses.
- **Named values** (decided by the owner on 2026-11-15; RunicDocs › Module contract). Production code (modules and
  programs) writes no bare string or number: every value with a meaning (a name, flag, key, path, size, rate, time,
  count, threshold, coordinate, exit code) is a named constant (`constexpr`, `k` prefix), defined once in the
  narrowest scope its users share, and every use refers to it. 0 and 1, true and false included: the name says what
  the choice affects (`RequestStop(kCleanExit)`, `maxFrames = kRunUntilStopped`); a field or setter named for the
  value counts as its name (`bool pressed = false`), and loop counters and a formula's own arithmetic stay bare
  (`i = 0`, `n + 1`). A log or error message used once keeps its wording where it is used, with its values from the
  constants; tests may write their values directly.
- **Names** (RunicDocs › Concurrency and names): a name says what the thing holds or does; what crosses threads says
  how (`MpscQueue`, `...Exchange`, `MainThreadQueue`) and its methods the direction (Post, Drain, Publish,
  AcquireLatest); the moments are the EndOfFrame, the TickBoundary and the SyncPoint ("safe point" is gone); the data a
  module offers for inspection is an Inspector, its editor screen a Panel.
- **No game content.** No RunicGame rules, names, numbers or content anywhere in this repository,
  tests and docs included. Tests use neutral IDs such as `engine:test_ability`.
- **No Agones, Kubernetes, database, gRPC or NATS** dependency in the Engine core (the RunicPlatform plugin reaches
  the Platform only through its pinned C++ client SDK).
- **The Engine core never depends on RunicPlatform or RunicGame.** Only the RunicPlatform plugin talks to the
  Platform; the Engine defines the online interfaces it implements. Interface targets a plugin implements
  (`Runic::NetworkTransport`, `Runic::SimulationPort`, the online interfaces) include only Core types.
- **Network encodes every realtime message**, envelope included. Protobuf (Platform) carries only service APIs and
  published facts.
- **Never block a simulation tick.** I/O and service work run on their own threads and only enqueue; results are
  applied at the TickBoundary through the Simulation's service port. Nothing in the simulation reads the wall clock;
  durations are times, or ticks marked with their domain.
- **Never mutate Flecs from an I/O callback.** Only the simulation's own phases mutate the world.
- **Local Flecs entity IDs never leave the process.** Across processes use `GlobalEntityId`,
  `GlobalPlayerId` and the other plain ID types in Core.
- **Do not silently resolve open questions** (RunicDocs › Architecture › Open questions, and the open decisions in
  the RunicDocs notes); ask the owner.

## Build

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug          # everything, with the tests
cmake --preset headless && cmake --build --preset headless && ctest --preset headless # what a server is built from
cmake --preset asan && cmake --build --preset asan && ctest --preset asan             # headless, ASan and UBSan
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan             # headless, ThreadSanitizer
```

The contract of the build is `cmake/README.md`. Do not change a pin in `cmake/Dependencies.cmake` without its SHA-256
(third-party folders carry their version; a library is fetched only when a configured module links it, and the
package that first links one adds its recipe there). If the network refuses the downloads, clone the library at the
pinned tag and pass `-DFETCHCONTENT_SOURCE_DIR_<NAME>=<folder>`; never change a pin to get around it.
`checks.catalog_sync` reads `../RunicDocs` (or `-DRUNIC_DOCS_DIR=<folder>`).

## Docs maintenance

- In the same change as the code: the module's `ARCHITECTURE.md` (its contract and package status) and its
  `README.md` when what a folder holds changes. A package's GitHub issue gets a comment with its commit; issues close
  when the phase's branch merges into `main`. RunicDocs' Development notes read the status from the issues.
- A change to the architecture or the plan (a rule, a catalog row, a package, a slice) is a RunicDocs change, made
  there by the owner or with the owner's approval, never a copy here. Then the code follows
  (`cmake/RunicModuleCatalog.cmake` must equal RunicDocs' Engine modules table: `checks.catalog_sync`).
- `docs/` is reserved for generated API documentation (Doxygen, later).
