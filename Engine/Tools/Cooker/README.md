# Runic::Cooker

Tools · Headless: tool (never shipped to players) · Packages: COOK-1, COOK-2, COOK-3, COOK-4, COOK-5, COOK-6, COOK-7, COOK-8 · Status:
COOK-1 implemented (slice 12; first built on the preview branch, then reworked); contract in [ARCHITECTURE.md](ARCHITECTURE.md)

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): Cooking orchestration and Runic format writers: Jolt cooking, Recast, meshoptimizer for collision, Zstandard; reading the Importer's output and Runic scenes (the standalone engine's row); runs in runic-cook, inside the RunicEditor and headless on build machines

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Core, Content, Assets, World, Physics, Navigation, Water (each runtime module owns its cooked format; the Cooker links its writer)

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | The module's API: the only headers other modules may include, by their path under `Public/` (flat unless noted below). No library types, except an approved exception recorded in `ARCHITECTURE.md`. | every package that adds API |
| [`Source/Orchestration/`](Source/Orchestration/README.md) | Cook jobs: what to cook, progress, incremental cooking of only what changed. | COOK-1 (slice 12), COOK-8 (slice 77+) |
| [`Source/Inputs/`](Source/Inputs/README.md) | What the Cooker reads: the Importer's assets in Build/Cache and the placements of a project's `.runicscene` files (no second glTF importer). | COOK-1 (slice 12) |
| [`Source/Collision/`](Source/Collision/README.md) | Jolt collision cooking, meshoptimizer for collision meshes. | COOK-1 (slice 12) |
| `Tests/` | GoogleTest tests, registered with CTest; one test executable per module. | every package |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract: purpose, public API, ownership, allowed and forbidden dependencies, threading, work packages and their status. | exists (COOK-1 contract) |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call. | exists (COOK-1) |

### Planned folders

Not created yet: each folder appears with the package that fills it, which takes the folder's README from the `layout` branch (`git checkout origin/layout -- Engine/Tools/Cooker/<folder>/README.md`), so the planned layout never moves (decided 2026-11-14).

| Folder | Holds | Packages |
| --- | --- | --- |
| `Source/Validation/` | Validation of data-driven definitions: invalid definitions fail the cook with clear errors. | COOK-2 (slice 43) |
| `Source/WorldCooking/` | World cooking from scenes: regions, sectors, sparse 3D cells, authored volumes, spawn areas, client cell visual lists. | COOK-3 (slice 45) |
| `Source/Packages/` | Random-access packages and manifests with Zstandard, in the format Runic::Assets reads. | COOK-3 (slice 45) |
| `Source/ClientPackages/` | Client packages: textures, LODs and materials as the Importer prepares them, packed with presets that exclude Tools/ and scripts. | COOK-4 (slice 47) |
| `Source/SkinnedMeshes/` | Skinned meshes and animation clips. | COOK-5 (slice 32) |
| `Source/NavTiles/` | Navigation tiles with Recast; spawn-area candidate points checked against the navmesh. | COOK-6 (slice 58) |
| `Source/WaterFragments/` | Water fragments and current fields. | COOK-7 (slice 70) |

## How the folders fill

COOK-1 (slice 12; reworked in slice 12) wrote `ARCHITECTURE.md`, `CMakeLists.txt`, three public headers (`CookInput.hpp`, `Cooker.hpp`, `ProjectInput.hpp`), `Source/Orchestration`, `Source/Inputs`, `Source/Collision` and the tests in `Tests/`. A planned folder appears when the package that fills it starts, with its README from the `layout` branch, so the planned layout never moves (decided 2026-11-14); a package writes inside this module's folder only, and reports any change another module needs instead of making it.

## Sources

The catalog row and package slices were read from RunicDocs › Architecture (as of 2026-11-13). When RunicDocs and this file disagree, RunicDocs wins.

- RunicDocs › Architecture › World authoring and cooking (Engine, Game) › Cooker, Cooked world files and packages
- RunicDocs › Architecture › Tools (Engine)
