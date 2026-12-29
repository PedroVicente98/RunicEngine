# cmake/ — the build helpers and checks

This folder holds the CMake helpers, the module catalog, the toolchain and the checks that the three repositories
share. This README is their reference: what each helper and check does, the presets, CI and the acceptance tests. It
is the contract of BUILD-1, the slice 0 package that builds the skeleton every later package stands on: the
`runic_add_module` helper, presets, CI, the test framework, the automated checks, the pinned third parties, the CPU
baseline and the catalogs compared with RunicDocs. It is the canonical contract for all three repositories;
RunicPlatform and RunicGame each keep a short `cmake/README.md` with their part. It is also the contract of BUILD-2
(slice 0): the build plumbing that lets every module package write only inside its own folder (unique public header
paths, modules from the catalog, third parties by need) and the name review of slice 0 (section BUILD-2 at the end).
The architecture itself is only in RunicDocs.

| Field | Value |
| --- | --- |
| Package | BUILD-1 (slice 0), Stage A · [RunicEngine#6](https://github.com/PedroVicente98/RunicEngine/issues/6) and its v5 issue |
| Repositories | RunicEngine (this file, the helpers and checks), RunicPlatform, RunicGame |
| Needs | — |
| Status | **v4: done** (built with Godot, merged into `main`). **v5: implemented on `phase/a`** (slice 0, Build without Godot): no repository builds Godot, godot-cpp or SCons; the Engine catalog is in the standalone layout with its RunicDocs table; sanitizer presets and CI jobs |
| Source | RunicDocs › Modules, work packages and the implementation contract (Module contract, Automated checks, BUILD-1), › Repositories, build targets and processes, › Vertical-slice roadmap (slice 0), › Godot-derived code; Security (CI hardening) |

## Done when

From the work package (v5): every repository configures and builds with no Godot, godot-cpp or SCons; the server
target links no presentation module; a forbidden link fails CI. Security: CI fails when a workflow references an
Action by tag.

Slice 0's runnable result (roadmap): Engine and empty game executables build in CI from the `external/` pins; headless
targets reach no presentation code; Runic::Math holds every math type (MATH-1); the decided renames land (BUILD-2);
shipping executables link the Engine and the game's modules together; the Engine catalog and its RunicDocs table move
to the standalone layout in the same change.

## Decisions in this contract

Approving this contract approves these choices. Version 4 built on Godot (decisions 10 to 13 and 17 of that version); version 5 removed it in slice 0 and replaced those rows.

| # | Decision | Status |
| --- | --- | --- |
| 1 | C++ test framework: **GoogleTest** with GoogleMock, one version for all three repositories | Decided (Decisions log) |
| 2 | GoogleTest **v1.17.0**, fetched like the other third parties: pinned archive URL and SHA-256 into `external/googletest-1.17.0`, reused when present, fetched only when tests are enabled | Proposal |
| 3 | The helpers and checks are **CMake** code and CMake scripts (`cmake -P`); no Python in the build | Decided |
| 4 | A module's include root is its `Public/` folder; headers are included by their path under it (for example `RenderData/RenderFrame.hpp`). A configure-time check fails when two modules or interface targets of the three repositories export the same path | Decided by the owner, 2026-11-12; built in BUILD-2 |
| 5 | The allowed-dependency rows of RunicDocs › Repositories, build targets and processes are written once more as a CMake **catalog** per repository, and `checks.catalog_sync` keeps the catalog equal to those tables, read from the RunicDocs checkout (`RUNIC_DOCS_DIR`, default `../RunicDocs`; the check is skipped when none is found) | Decided; source changed to RunicDocs on 2026-11-13 |
| 6 | CI is **GitHub Actions**. Required jobs run on Linux (Ubuntu 24.04, GCC and Clang); a Windows MSVC 2022 job is non-blocking until a module needs Windows | Proposal |
| 7 | CPU baseline option `RUNIC_CPU_BASELINE`, default `x86-64-v3` (`-march=x86-64-v3`, `/arch:AVX2`); `none` leaves the compiler's default target. Jolt's SIMD options follow it | Proposal (the baseline itself is decided) |
| 8 | Warnings: `-Wall -Wextra -Wpedantic` (or `/W4 /permissive-`) on every Runic target, **`-Werror=float-conversion`** always (the Decisions log type rule), all warnings as errors with `RUNIC_WARNINGS_AS_ERRORS=ON` in CI | Proposal |
| 9 | The pre-v3 scaffold (`include/RunicEngine/*`, `src/*`, `tests/.gitkeep`) is removed; every `Engine/<Group>/<Module>/` folder and its subsystem folders exist from the start with a README (decided by the owner on 2026-11-12; since 2026-11-14 `main` keeps only the folders in use and the full layout is on the `layout` branch); a module's first package adds its `CMakeLists.txt` and `ARCHITECTURE.md` | Done |
| 10 | **No Godot in the build** (v5, slice 0): no submodule, no libgodot, no godot-cpp, no SCons. Godot 4.7.2's code is copied once into the modules that derive from it and rewritten in Runic types (RunicDocs › Godot-derived code); the copy is a source, not a dependency | Decided (RunicDocs, 9 December 2026) |
| 11 | The RunicEditor, written in ImGui by EDT-1 (slice 9), lives in `Engine/Programs/RunicEditor/`; until then the Engine has no editor program | Decided (RunicDocs › Standalone runtime and editor) |
| 12 | The transitional bundle `Runic::Runtime` went with v4's slice 1 (decision D1, 2026-11-14); a group's name is its umbrella target (`Runic::Presentation`) | Done |
| 13 | Third-party source folders carry their version (`external/flecs-4.2.0`, …), and `runic_pinned_source_dir` replaces the folder FetchContent caches from an earlier pin, so changing a pin can never silently reuse an old tree, even in an existing build folder (a cached folder outside `external/` is a developer override and is kept) | Done |
| 14 | Folder names: PascalCase for what the architecture defines (`Engine/<Group>/<Module>/` with `Public/`, `Source/`, `Tests/`; `Engine/Programs/` for the Engine's executables), lowercase for repository plumbing (`cmake/`, `docs/`, `external/`, `scripts/`, `tests/`, `build/`); never two folders that differ only by case (Windows and macOS would merge them) | Decided by the owner, 2026-11-09 |
| 15 | `external/` holds all third-party code as pinned, versioned downloads (ignored by git); no submodules | Decided by the owner, 2026-11-09; submodules gone in v5 |
| 16 | Sanitizer presets: `asan` (AddressSanitizer with UBSan, no recovery) and `tsan` (ThreadSanitizer) build the headless modules and programs; CI runs both | Proposal (slice 0, v5) |

Not in BUILD-1: Jolt 5.6.0 in double precision (PHYS-1 moved the pin there, with the archive's SHA-256 `6e069ee0172478cc78182047aac87e5310ba14a67a53348ae14cc37801fd3f8e`), any module code, the include check of `Source/Boundary/` (REN-1, slice 2, with the first derived module).

## Interface: CMake helpers

All helpers live in `cmake/` in this repository. A consumer gets them with `list(APPEND CMAKE_MODULE_PATH "${RUNIC_ENGINE_DIR}/cmake")` and `include(RunicModule)`; RunicPlatform and RunicGame add the Engine with `add_subdirectory` first.

| File | Provides |
| --- | --- |
| `cmake/RunicModule.cmake` | `runic_catalog_module`, `runic_catalog_interface`, `runic_third_party`, `runic_add_module`, `runic_add_interface_target`, `runic_add_native_target`, `runic_add_group`, `runic_add_catalog_modules`; includes the four files below |
| `cmake/RunicChecks.cmake` | `runic_mark_presentation`, `runic_check_headless`, `runic_mark_development`, the deferred end-of-configure checks (unique public header paths, derived code's includes, links) |
| `cmake/RunicThirdParty.cmake` | `runic_third_party_recipe`, `runic_require_third_party`, `runic_fetch_archive`, `runic_fetch_files` (third parties by need) |
| `cmake/RunicTesting.cmake` | `runic_enable_tests` (GoogleTest pin, CTest discovery) |
| `cmake/RunicToolchain.cmake` | `runic_apply_toolchain`, `runic_apply_cpu_baseline`, `runic_enable_warnings`, `runic_fatal` |
| `cmake/RunicModuleCatalog.cmake` | The Engine catalog: one `runic_catalog_module` call per row of RunicDocs › Repositories, build targets and processes › Engine modules (49 rows, the standalone layout since slice 0) |
| `cmake/Dependencies.cmake` | The recipes of the Engine's pinned third parties (Flecs 4.2.0, GLM 1.0.3, Jolt 5.6.0 in double precision), by library ID; nothing is fetched until a configured module links it (GLM since MATH-1, Flecs since ECS-1, Jolt since PHYS-1) |
| `cmake/checks/PublicHeaderScan.cmake` | Script: library types in `Public/`; godot-cpp anywhere |
| `cmake/checks/SourceIncludeScan.cmake` | Script: includes of another module's `Source/` |
| `cmake/checks/CatalogSync.cmake` | Script: the catalog equals the module tables of RunicDocs › Repositories, build targets and processes |
| `cmake/checks/DocsCheck.cmake`, `DocsRules.cmake` | Script: a module code change without its `ARCHITECTURE.md` |
| `cmake/checks/WorkflowPinCheck.cmake` | Script: an Action referenced by tag or branch instead of a full commit SHA |
| `cmake/checks/MathScan.cmake` | Script: GLM used outside Runic::Math |
| `cmake/checks/GodotHeaderScan.cmake` | Script: a Godot-derived file whose license header or line of origin is missing or changed |

Every diagnostic is one line that starts with `RUNIC:` and names the module, the offending target and the catalog row. The lines are printed verbatim (`message(NOTICE)`) before configure stops, because `message(FATAL_ERROR)` re-wraps text at 80 columns.

### runic_catalog_module

```cmake
runic_catalog_module(<Name>
    GROUP <Group>                          # Foundation, SimulationCore, …; Platform and Game use their own labels
    [ALLOWS <target>...]                   # module targets it may link (the "Depends on" column)
    [THIRD_PARTY <id-or-target>...]        # third parties it may link, PRIVATE unless listed in PUBLIC_EXCEPTIONS
    [PUBLIC_EXCEPTIONS <id>...]            # approved Public/ exceptions: glm, behaviortree-nodes
    [ALLOWS_ANY_MODULE]                    # the editor modules ("Most modules" in the table)
    [DEVELOPMENT]                          # development builds only (DevOverlay): left out, and checked, when RUNIC_ENGINE_DEVELOPMENT is OFF
    HEADLESS <yes|no|tool|never-shipped>)  # the Headless column
```

Declares what a module may link. A module that is not in the catalog cannot be created. `ALLOWS` is a ceiling: a module links only what its packages use. A target name in `ALLOWS` uses the full alias (`Runic::Core`, `RunicPlatform::Contracts`).

```cmake
runic_catalog_interface(<Name> FROM <Module>)   # a header-only interface target; it may link Runic::Core only
runic_third_party(<id> TARGETS <target>... [PRESENTATION] [INFRASTRUCTURE])
```

`runic_third_party` maps a library ID to its real targets (Dependencies.cmake: `flecs`, `glm`, `jolt`, and each later recipe). `PRESENTATION` marks the targets for the headless check; `INFRASTRUCTURE` (gRPC, NATS, Agones, database clients) makes them forbidden to every Engine target. A linked target that is neither a module, an interface target, nor a registered or listed third party fails configure.

### runic_add_module

```cmake
runic_add_module(<Name> GROUP <Group> [PUBLIC_DEPS <target>...] [PRIVATE_DEPS <target>...] [HEADLESS])
```

Called once in the module's own `CMakeLists.txt` (in the Engine: `Engine/<Group>/<Name>/CMakeLists.txt`), which `runic_add_catalog_modules` adds to the build; no other file lists the module.

| Behavior | Rule |
| --- | --- |
| Target and alias | Target `<namespace>_<name>` in lower case, alias `<Namespace>::<Name>`; the namespace comes from `RUNIC_MODULE_NAMESPACE` in the calling directory (`Runic`, `RunicPlatform`, `RunicGame`) |
| Sources | `Source/**/*.cpp` → a static library; no source files → an INTERFACE library (its dependencies are all interface) |
| Include root | `Public/` is the only include directory exported; `Source/` is added PRIVATE and never exported. Every header path under `Public/` is unique across the build (BUILD-2) |
| Language | C++20 without extensions, the warnings and the CPU baseline (`runic_apply_toolchain`) |
| Tests | When tests are enabled, `Tests/**/*.cpp` → one executable `<Namespace><Name>Tests` (namespaced, so `Runic::Client` and `RunicGame::Client` never collide) linking the module, `GTest::gtest_main` and `GTest::gmock`, registered with `gtest_discover_tests` and the CTest label `module` |
| Third parties | A dependency that names a recipe ID (`glm`) or one of its targets (`glm::glm`) fetches that recipe once when the row lists it; an ID links the recipe's targets (section Third parties by need) |
| Catalog | Configure fails if `<Name>` is not in the catalog, if `GROUP` or `HEADLESS` disagree with it, or if a module dependency is not in `ALLOWS` |
| PUBLIC third parties | Configure fails if a third-party target is in `PUBLIC_DEPS` without a matching `PUBLIC_EXCEPTIONS` entry (`glm` → GLM, `behaviortree-nodes` → BehaviorTree.CPP). Flecs has no exception since 2026-11-12: the Flecs world is reachable only through the opt-in `Runic::ECSNative` target (section runic_add_native_target, added by ECS-1) |
| Headless | `HEADLESS` registers the module for the headless check; a module whose row is `no`, `tool` or `never-shipped` is marked presentation automatically |
| Directions | Configure fails on an Engine target linking any `RunicPlatform::` or `RunicGame::` target, a Platform target linking `RunicGame::`, or an Engine target linking an infrastructure library |

### runic_add_interface_target

```cmake
runic_add_interface_target(<Name> FROM <Module> HEADERS <dir>)
```

The one header-only interface target a module may export for an interface the Platform implements (`Runic::NetworkTransport` from Network, `Runic::SimulationPort` from Simulation). An INTERFACE library with `<dir>` as include root, linking only `Runic::Core`; configure fails at the end of configure if anything else was linked to it. It lives in `<module folder>/<Name>/` with its own `CMakeLists.txt` (`HEADERS ${CMAKE_CURRENT_SOURCE_DIR}`), which `runic_add_catalog_modules` adds even when the module itself is not configured.

### runic_add_native_target

```cmake
runic_add_native_target(<Name> FROM <Module> HEADERS <dir> LIBRARY <third-party id>)
```

The opt-in door to a library a module keeps private (ECS-1). An INTERFACE library with `<dir>` as include root,
outside `Public/`, that carries `<Module>` and the library's targets; the module's own `CMakeLists.txt` calls it after
`runic_add_module`, and the folder is `<module folder>/<Name>/`. The architecture defines one: `Runic::ECSNative`, the
native Flecs world, **discouraged**. It has no catalog row: any module whose row allows `<Module>` may link it, in
`PRIVATE_DEPS` only, so the library never reaches that module's users or its `Public/` headers (the public-header
scan still applies).

| Behavior | Rule |
| --- | --- |
| Checks at the call | Configure fails if `<Module>` is not a configured module, if `<third-party id>` is not in its catalog row or the module does not link it, or if `<dir>` is not a directory |
| Checks at the end of configure | Configure fails if a module links it PUBLIC, or if the module's row does not allow `<Module>` |
| Listing | The end of configure prints `RUNIC: native target Runic::ECSNative (flecs, discouraged) is linked by: <modules>` (or `no module`), so every use stays visible |
| Header paths | Its headers count in the unique-header-path check |

### runic_add_group

```cmake
runic_add_group(<Group> MODULES <target>...)
```

The umbrella INTERFACE target of a group (`Runic::GameplayAPI`), linking only its modules. `runic_add_catalog_modules` creates the Engine's umbrellas from the modules it configures; nothing else calls it.

### runic_add_catalog_modules

```cmake
runic_add_catalog_modules(ROOT <dir> LAYOUT <GROUP|NAME>
    [FOLDERS <Name>=<dir>...]              # a module whose folder is elsewhere (RunicPlatform: Contracts=proto)
    [PRESENTATION <bool>] [TOOLS <bool>]
    [MODULES <name>...|ALL])
```

Modules from the catalog (BUILD-2): adds every catalogued module of the calling directory's namespace whose folder has
a `CMakeLists.txt`, so a module's first package adds only that file and never edits a shared one. Each repository
calls it once: the Engine in `Engine/CMakeLists.txt`, RunicPlatform and RunicGame in their top-level `CMakeLists.txt`.

| Behavior | Rule |
| --- | --- |
| Folders | `LAYOUT GROUP`: `<ROOT>/<Group>/<Module>/` (the Engine). `LAYOUT NAME`: `<ROOT>/<Module>/` (RunicPlatform `cpp/`, RunicGame `Source/`) |
| Order | Catalog order, so Core comes first |
| Build options | A row whose Headless value is `no` needs `PRESENTATION`; `tool` and `never-shipped` need `TOOLS`. The Engine passes `RUNIC_ENGINE_ENABLE_PRESENTATION` and `RUNIC_ENGINE_BUILD_TOOLS`, RunicGame `RUNIC_GAME_BUILD_CLIENT` and `RUNIC_GAME_BUILD_EDITOR` |
| Allowlist | `MODULES` keeps the named modules and interface targets and everything their rows allow, transitively; given with no value it keeps none; `ALL` (or no `MODULES`) keeps every row. The Engine passes `RUNIC_ENGINE_MODULES` |
| Interface targets | A catalogued interface target joins when `<module folder>/<Target>/CMakeLists.txt` exists (it calls `runic_add_interface_target(<Target> FROM <Module> HEADERS ${CMAKE_CURRENT_SOURCE_DIR})`), even when its module is not configured: the Platform links `Runic::NetworkTransport` without `Runic::Network` |
| Groups | `LAYOUT GROUP`: the umbrella target `<Namespace>::<Group>` of each group with a configured module, linking those modules, so `Runic::GameplayAPI` grows as its modules arrive |
| Checks | Configure fails when a folder's `CMakeLists.txt` does not create its row's target, and (`LAYOUT GROUP`) when `<ROOT>/<Group>/<Name>/CMakeLists.txt` exists in a module group with no row of that name and group |
| Report | One line per call: `RUNIC: <Namespace> catalog: configured …; groups …; off in this build …` |

The Engine's programs are not catalogued: `Engine/CMakeLists.txt` adds each `Engine/Programs/<Program>/` whose folder
has a `CMakeLists.txt`. RunicServer and RunicBot need `RUNIC_ENGINE_BUILD_PROGRAMS`, RunicClient also presentation,
the RunicEditor the tools. The package that shows its result in a program writes that file (APP-1: RunicServer;
GDB-1: RunicClient).

### Third parties by need

```cmake
runic_third_party_recipe(<id> TARGETS <target>... FETCH <function> [PRESENTATION] [INFRASTRUCTURE])
runic_require_third_party(<id>...)
runic_fetch_archive(<name> FOLDER <folder> URL <url> SHA256 <hash> [SOURCE_SUBDIR <dir>])
runic_fetch_files(<name> FOLDER <folder> URL <base url> FILES <file> <sha256>...)
```

| Behavior | Rule |
| --- | --- |
| Recipe | A library ID, the targets it provides and the function that brings it in (`cmake/Dependencies.cmake`: `flecs`, `glm`, `jolt`). Declaring a recipe fetches nothing |
| By need | `runic_add_module` requires the recipe behind each dependency that names a recipe ID (`PUBLIC_DEPS glm` stands for `glm::glm`) or one of its targets, when the module's row lists the library. A library no configured target needs is never downloaded; one the row does not list is never fetched, and the end-of-configure check reports the link |
| Once | A recipe runs once per build tree, whichever repository asks first; its targets are then registered with `runic_third_party` and marked `SYSTEM` |
| Quiet | A third-party library the build compiles (not an interface or imported target) compiles with warnings off (`-w`, `/w` with MSVC), as Godot builds its `thirdparty` folder (`disable_warnings()`): Runic never edits third-party code, so its warnings are not Runic's to fix (REN-6, D95) |
| Pins | `runic_fetch_archive` downloads a SHA-256 checked archive once into the Engine's `external/<FOLDER>` (the folder carries the version) and reuses it in every build tree of the three repositories. The package that first links a library adds its recipe, pinned the same way |
| Pinned files | `runic_fetch_files` does the same for code that comes as single files rather than an archive (Godot's own third-party files, such as its etcpak block decoders, REN-6, D94): each file from `<base url>/<file>`, checked against its SHA-256 at every configure and downloaded again only when missing or different; `<name>_SOURCE_DIR` names the folder |

### Presentation marking and the headless check

```cmake
runic_mark_presentation(<target>...)   # targets a headless target must never reach
runic_check_headless(<target>...)      # executables and libraries that must stay headless
runic_mark_development(<target>...)    # targets a shipping build must never reach (DEV-1)
```

- Marked presentation: every module whose row is not `yes` (Window, Renderer, Text, UI, Client, Camera, Animation, Audio, DevOverlay, the tools and the editor modules). Each later package that brings a presentation library (SDL3, Vulkan, ImGui, RmlUi, an audio backend) marks it in the same change.
- At the end of configure (a deferred call in the top-level directory) every target registered with `runic_check_headless` and every `HEADLESS` module has its full link closure walked (`LINK_LIBRARIES` and `INTERFACE_LINK_LIBRARIES`, through `$<LINK_ONLY:…>`). Reaching a marked target fails configure with the chain, for example `RUNIC: headless target RunicGameServer reaches presentation target Runic::Renderer through Runic::Client`.
- Shipping builds (DEV-1): with `RUNIC_ENGINE_DEVELOPMENT` off, the same pass walks every executable of the build (each directory's targets, recursively), except a target marked development itself, and reaching a `runic_mark_development` target fails configure, for example `RUNIC: shipping target RunicGameClient reaches development target imgui::imgui through Runic::DevOverlay`. DevOverlay and the ImGui and Tracy recipes mark themselves.
- Unique public header paths (BUILD-2): at the end of configure, every header (`.h`, `.hh`, `.hpp`, `.hxx`, `.inl`, `.ipp`) under each module's `Public/` and each interface target's folder is compared by its path under that root, without case (Windows and macOS file systems ignore it). Two roots exporting one path fail configure, for example `RUNIC: header path RenderData/RenderFrame.hpp is exported by both Runic::Core and RunicGame::Client: …`. RunicGame configures the three repositories together, so its builds compare all three.
- Derived code's includes (REN-1; RunicDocs › Godot-derived code › The boundary of every derived module): a module with a `Source/Boundary/` folder holds code derived from Godot. Every `#include` in its `Source/` files outside `Boundary/` is matched against the header paths the build's `Public/` roots export; one that belongs to another module (Core and Math excepted) fails configure, for example `RUNIC: derived code Runic::Renderer Source/Device/RenderDevice.cpp includes Window.hpp of Runic::Window: only Public/ and Source/Boundary/ include other modules`. Third-party headers are not modules and stay allowed.
- When every deferred check passes, configure prints `RUNIC: public header paths are unique (<n> headers)` , `RUNIC: derived code includes no other module (<n> files)` when the build has derived modules, and `RUNIC: link checks passed (<n> targets)`.
- RunicGame registers `RunicGameServer`; with the `server-only` preset, which configures no presentation, this is the headless build of the game's server that RunicDocs › Automated checks require: a server that reaches a presentation module fails.

### runic_enable_tests

```cmake
runic_enable_tests()   # once per top-level project, when its *_BUILD_TESTS option is ON (a macro)
```

Fetches GoogleTest (decision 2), sets `INSTALL_GTEST OFF` and `gtest_force_shared_crt ON`, calls `enable_testing()` in the caller's directory and `include(GoogleTest)`.

## Scans (CMake scripts, run by CTest with the label `checks` and by CI)

| Script | Input | Fails when |
| --- | --- | --- |
| `PublicHeaderScan.cmake` | `-DROOT=<repo> -DCATALOG=<file>` | A header under a module's `Public/` includes or names a library (Flecs, GLM, Jolt, BehaviorTree.CPP, Detour/Recast, GameNetworkingSockets, gRPC, NATS, Agones, Protobuf, Prometheus, Zstandard, meshoptimizer, bgfx, RmlUi, ImGui, SDL) without the module's approved exception; or any file of a module uses godot-cpp (the Engine links no Godot) |
| `SourceIncludeScan.cmake` | `-DROOT=<repo>` | Any file includes a path inside another module's `Source/` |
| `CatalogSync.cmake` | `-DCATALOG=<file> -DDOCS=<RunicDocs note> -DTABLE=<engine\|platform\|game>` | A module, its group, an allowed module dependency or its Headless value differs between the catalog and its table in RunicDocs › Repositories, build targets and processes |
| `DocsCheck.cmake` | `-DCHANGED=<file> -DROOT=<repo> [-DRULES=<file>]` | A code change under a module folder has no change to that module's `ARCHITECTURE.md` (its contract and package status; a README-only change needs none) |
| `WorkflowPinCheck.cmake` | `-DROOT=<repo>` | A `uses:` in `.github/workflows/` is not `owner/repo@<40-hex SHA>` (local actions and digest-pinned images are allowed) |
| `MathScan.cmake` | `-DROOT=<repo>` | A file outside the Math module includes a GLM header or names `glm::` (MATH-1) |
| `GodotHeaderScan.cmake` | `-DROOT=<repo>` | A file that says it derives from Godot (`// Runic: derived from Godot Engine`) has no Godot license header, a file with Godot's header has no line of origin, or the header is not Godot's word for word: a border line, the Godot file's name padded to the border's width, Godot's notice, then the line of origin (C and C++ files and `.glsl`; RunicDocs › Godot-derived code) |

The scans skip `tests/build/fixtures/` (whose trees break the rules on purpose), `external/`, and build folders. A failing check is fixed by changing the code, never by widening the catalog; widening a row is an owner decision recorded in the architecture first.

## Options and presets (this repository)

| Option | Default | Meaning |
| --- | --- | --- |
| `RUNIC_ENGINE_BUILD_TESTS` | top-level project | `runic_enable_tests`, module tests, `tests/build/` and the program checks |
| `RUNIC_ENGINE_MODULES` | `ALL` | The Engine modules a build configures (`runic_add_catalog_modules` `MODULES`): `ALL`, or module and interface-target names whose catalog closure is configured. RunicPlatform's standalone build sets it empty until a Platform package links an Engine module |
| `RUNIC_ENGINE_BUILD_PROGRAMS` | top-level project | The Engine's RunicServer and RunicBot, and RunicClient with presentation, once their folders have a `CMakeLists.txt` |
| `RUNIC_ENGINE_ENABLE_PRESENTATION` | top-level project | The modules whose row says Headless `no` (Window, Renderer, Client...) and RunicClient |
| `RUNIC_ENGINE_BUILD_TOOLS` | top-level project | The modules whose row says `tool` or `never shipped` (Importer, Cooker, the editor modules), the RunicEditor and runic-cook |
| `RUNIC_ENGINE_DEVELOPMENT` | `ON` | A development build: the development overlay (`Runic::DevOverlay`, DEV-1) and Dear ImGui are configured, and Core records the CPU timeline's zones and links Tracy (DEV-4; `RUNIC_DEVELOPMENT_BUILD` 1). `OFF` is a shipping build: neither is, and configure fails when an executable reaches a target marked with `runic_mark_development` (`RUNIC: shipping target … reaches development target …`) |
| `RUNIC_CPU_BASELINE` | `x86-64-v3` | Decision 7 |
| `RUNIC_PHYSICS_DEBUG_VIEW` | `ON` | Jolt is built with its debug renderer, which Physics' debug view draws through (PHYS-3, slice 11); off, `PhysicsWorld::ExtractDebugGeometry` reports the view unavailable |
| `RUNIC_WARNINGS_AS_ERRORS` | `OFF` | CI sets `ON` |

| Configure preset | For |
| --- | --- |
| `debug`, `release` | Everything: helpers, every configured module with presentation and tools, the Engine's programs, the tests |
| `shipping` | `release` with `RUNIC_ENGINE_DEVELOPMENT` and the tools off: what a game client ships from; DevOverlay and ImGui are not configured, and the shipping check proves no executable reaches them (DEV-1) |
| `headless` | Presentation and tools off: what a server is built from; proves no headless target reaches presentation code |
| `asan` | `headless` under AddressSanitizer and UBSan (decision 16) |
| `tsan` | `headless` under ThreadSanitizer (decision 16) |
| `ci-gcc`, `ci-clang` | `debug` with the compiler fixed and warnings as errors |

Build presets match. Test presets: `debug` (all), `checks`, `release`, `headless`, `asan` and `tsan` (labels `module`
and `programs`), `ci-gcc`, `ci-clang`.

## CI (this repository)

`.github/workflows/ci.yml`, on pushes to main and on pull requests. Every Action is pinned to a full commit SHA, the default token is read-only, credentials are not persisted, and no job uses a secret, so fork pull requests get nothing to leak. `.github/dependabot.yml` opens pull requests for Action updates; nothing merges automatically.

| Job | Runs | Required |
| --- | --- | --- |
| `build-gcc`, `build-clang` | `ci-gcc` / `ci-clang`: configure, build, `ctest` | Yes |
| `headless` | `headless` preset: configure (the headless check runs), build, `ctest -L checks` | Yes |
| `sanitizers-asan`, `sanitizers-tsan` | `asan` / `tsan`: configure, build, the module and program tests | Yes |
| `docs` | `DocsCheck` on the pull request's changed files | Yes (pull requests only) |
| `build-msvc` | Headless configure, build and tests on Windows with MSVC 2022 | No (decision 6) |

## RunicPlatform and RunicGame

Their parts are in their own `cmake/README.md`. In short:

- **RunicPlatform** adds the Engine with tests, tools and presentation off, so its standalone build configures the
  helpers and never Flecs, GLM or Jolt; adds its catalog; runs C++ and Go CI with govulncheck. It never built Godot.
- **RunicGame** keeps its catalog (Shared, Server, Client; the Godot editor library left in slice 0), registers
  `RunicGameServer` with `runic_check_headless`, and builds both executables on the Engine's entry point with no Godot.
  GAME-0 (slice G1) drops its submodules for the sibling or registered Engine and moves its catalog to the standalone
  layout; GAME-1 (slice G2) makes it a `.runicproject`.

## Acceptance tests

`tests/build/` holds the build tests. Each one configures a small fixture project under `tests/build/fixtures/` against this repository's helpers (driver: `tests/build/RunFixture.cmake`) and expects success, a configure failure with a given `RUNIC:` message, or a build failure; the scan tests run a check script on a fixture tree (driver: `tests/build/RunScript.cmake`). They run on their own with `cmake -S tests/build -B build/build-tests -G Ninja && ctest --test-dir build/build-tests`.

| Test | Fixture | Passes when |
| --- | --- | --- |
| `build.module_layout` | `module_layout` | A module with `Public/`, `Source/` and `Tests/` builds, `Fixture::Alpha` exists, and its GoogleTest test `AlphaValue.Answer` is discovered and passes |
| `build.header_only_module` | `header_only_module` | A module with only `Public/` becomes an INTERFACE target that another module uses |
| `build.source_not_exported` | `source_not_exported` | A module that includes another module's `Source/` header fails to compile |
| `build.not_in_catalog` | `not_in_catalog` | Configure fails with `RUNIC:` naming the module missing from the catalog |
| `build.forbidden_link` | `forbidden_link` | A module linking a target outside its catalog row fails configure, naming both |
| `build.public_third_party` | `public_third_party` | A third party in `PUBLIC_DEPS` without a `PUBLIC_EXCEPTIONS` entry fails configure |
| `build.wrong_direction` | `wrong_direction` | A `Runic::` module linking a `RunicPlatform::` target fails configure, even when its row allows it |
| `build.interface_target` | `interface_target` | An interface target that links anything but `Runic::Core` fails configure |
| `build.native_target` | `native_target` | A module opts into a native target PRIVATE; configure passes and lists it as the target's one user |
| `build.native_target_public` | `native_target_public` | A native target linked PUBLIC fails configure |
| `build.native_target_not_allowed` | `native_target_not_allowed` | A module whose row does not allow the native target's module fails configure |
| `build.headless_module` | `headless_module` | A `HEADLESS` module that reaches a marked presentation target through another target fails configure with the chain |
| `build.headless_executable` | `headless_executable` | `runic_check_headless` on an executable that reaches a marked target fails configure |
| `build.headless_executable_clean` | `headless_executable` | The same executable without the edge passes and prints `RUNIC: link checks passed` |
| `build.shipping_executable` | `shipping_executable` | With `RUNIC_ENGINE_DEVELOPMENT` off, an executable that reaches a `runic_mark_development` target fails configure (DEV-1) |
| `build.shipping_executable_clean` | `shipping_executable` | The same executable without the edge passes |
| `build.cpu_baseline_default` | `cpu_baseline` | With the default baseline, a source that requires `__AVX2__` and `__FMA__` compiles (x86-64 GCC and Clang) |
| `build.cpu_baseline_none` | `cpu_baseline` | With `RUNIC_CPU_BASELINE=none`, AVX2 is off |
| `build.public_header_duplicate` | `public_header_paths` | Two modules exporting `Shared/Name.hpp` fail configure naming both (BUILD-2) |
| `build.public_header_duplicate_case` | `public_header_paths` | `Shared/Name.hpp` and `shared/name.hpp` clash too |
| `build.public_header_duplicate_interface` | `public_header_paths` | A module exporting the path of an interface target's header fails configure |
| `build.public_header_unique` | `public_header_paths` | Distinct paths pass and are counted; README files in `Public/` are ignored |
| `build.catalog_modules` | `catalog_modules` | Discovery adds the headless modules with a `CMakeLists.txt` in catalog order, the interface target and the Foundation umbrella; a row without a `CMakeLists.txt` and the `Programs/` folder are never added |
| `build.catalog_modules_options` | `catalog_modules` | With presentation and tools on, the `no` and `tool` modules and their group umbrellas join |
| `build.catalog_modules_allowlist` | `catalog_modules` | `MODULES View` adds View and its catalog closure (Beta, Alpha) and nothing else |
| `build.catalog_modules_none` | `catalog_modules` | An empty `MODULES` adds nothing |
| `build.catalog_modules_stray` | `catalog_modules` | A `CMakeLists.txt` in a group folder with no catalog row fails configure |
| `build.third_party_by_need` | `third_party_need` | Two modules linking a recipe (by ID and by target) configure it once |
| `build.third_party_unused` | `third_party_need` | With no module linking it, the recipe never runs |
| `build.third_party_not_in_row` | `third_party_need` | A module linking a recipe its row does not list fails configure, and the library is not fetched |
| `build.engine_headless_configure` | this repository | The Engine configures with presentation and tools off, the helpers run, and no godot-cpp build tree or libgodot exists |
| `checks.public_header_forbidden` | `scan_tree/public_forbidden` | The scan fails on `#include <flecs.h>` in a `Public/` header |
| `checks.public_header_exception` | `scan_tree/public_exception` | The scan passes on GLM in a module whose row lists the exception |
| `checks.public_header_godot_outside` | `scan_tree/godot_outside` | The scan fails on godot-cpp in a module (no module may use it) |
| `checks.source_include_scan` | `scan_tree/source_include` | The scan fails on an include of another module's `Source/` |
| `checks.docs_check_missing` | `scan_tree/docs_check` | A change list with module code and no contract update fails |
| `checks.docs_check_complete` | `scan_tree/docs_check` | The same change with the module's `ARCHITECTURE.md` passes |
| `checks.workflow_pin_tag` | `scan_tree/workflow_tag` | A workflow with `actions/checkout@v4` fails |
| `checks.workflow_pin_sha` | `scan_tree/workflow_sha` | A workflow pinned by SHA, with a local action, passes |
| `checks.math_outside` | `scan_tree/math_outside` | The scan fails on GLM in a module other than Math |
| `checks.godot_header_broken` | `scan_tree/godot_header` | The scan fails on a license header that lost its border line and gained another file's name |
| `checks.repository_public_headers`, `checks.repository_source_includes`, `checks.repository_math`, `checks.repository_workflow_pins`, `checks.repository_godot_headers` | this repository | This repository passes every scan |
| `checks.catalog_sync` | this repository | `cmake/RunicModuleCatalog.cmake` equals the Engine modules table of RunicDocs (skipped when no RunicDocs checkout is found; CI checks it out) |

Program checks (label `programs`): `programs.runic_server*` (the fixed loop, the clock, a bad setting, the parallel
demo) and `programs.runic_client` (60 frames with no window, exit code 0). Module tests carry the label `module`.

Result on the reference machine (Linux, GCC 16): see the slice 0 note in `phase-a/` for the counts of each preset.

## Pins between the repositories

The Engine has no submodules. Until GAME-0 (slice G1), RunicPlatform and RunicGame still pin this repository (and
RunicGame the Platform) as submodules, and their `*-siblings` presets build against the sibling checkouts
(`../RunicEngine`, `../RunicPlatform`); after G1 a project names the Engine version it builds against, and a source
build the Engine's path. Branches merge into `main` in Needs order (RunicEngine, RunicPlatform, RunicGame), by
fast-forward or a merge commit, never squashed or rebased (a squash or a rebase would leave the pins naming commits
that are not on `main`).

## BUILD-2

| Field | Value |
| --- | --- |
| Package | BUILD-2 (slice 0), Stage A · [RunicEngine#198](https://github.com/PedroVicente98/RunicEngine/issues/198) |
| Repositories | RunicEngine (the helpers, checks and tests above), RunicPlatform, RunicGame |
| Needs | BUILD-1 |
| Status | **v4: done** (merged into `main`). **v5: the name review implemented on `phase/a`** (slice 0) |
| Source | Decisions of the owner on 2026-11-12 (RunicDocs › Decisions log › Includes, Modules from the catalog, Third parties by need); the name review of 5 to 9 December 2026 (RunicDocs › Concurrency and names) |

Build plumbing, built before CORE-1 so every module package writes only inside its own folder:

- **Unique public header paths.** Every header path under the include roots of a build is unique, without case
  (section Presentation marking and the headless check). Tests `build.public_header_*`.
- **Modules from the catalog.** `runic_add_catalog_modules` adds each catalogued module whose folder has a
  `CMakeLists.txt`, its interface targets and its group's umbrella; `Engine/CMakeLists.txt` adds the Engine's programs
  the same way. RunicPlatform (`cpp/`, Contracts in `proto/`) and RunicGame (`Source/`) call it too. Tests
  `build.catalog_modules*`.
- **Third parties by need.** Recipes in `cmake/Dependencies.cmake`; a library is fetched once, into its versioned
  `external/` folder, when a configured module links it. Tests `build.third_party_*`.
- **The name review of slice 0** (v5; RunicDocs › Concurrency and names › First rename list): Runic::World becomes
  Runic::Spatial (module, folder, namespace, target); "safe point" becomes EndOfFrame (the Application's frame),
  TickBoundary (between ticks) and SyncPoint (between system phases); inspection providers become Inspectors (data, in
  the module, registered in Core) and Panels (screens, in the editor); the Diagnostics layer becomes the AttachChannel
  when Network arrives. EventHub stays. No old name is left in the code.

Done when: a duplicate header path fails configure naming both modules; a module joins the build by adding only its own
`CMakeLists.txt`; a third party that no configured target links is never downloaded; no old name is left in the code;
every existing test still passes.
