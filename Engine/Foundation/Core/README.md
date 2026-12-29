# Runic::Core

Foundation · Headless: yes · Packages: CORE-1, CORE-2, CORE-3, CORE-4, CORE-5, CORE-6, CORE-7, CORE-8 · Status:
CORE-1 implemented (slice 1); CORE-3 implemented (slice 2); CORE-2 and CORE-8 implemented (slice 3); contract in [ARCHITECTURE.md](ARCHITECTURE.md)

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): Plain ID types, time types, world-space types (WorldPosition, WorldDelta) on Runic::Math, memory, logging, config, worker pool, metrics registry, debug-stream registry, the Inspector registry; RenderData (plain render structs shared by the Client, the Renderer and debug tools, including DebugGeometry and the debug-draw API)

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): —

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | The module's API: the only headers other modules may include, by their path under `Public/` (flat unless noted below). No library types, except an approved exception recorded in `ARCHITECTURE.md`. | every package that adds API |
| [`Public/RenderData/`](Public/RenderData/README.md) | Public RenderData headers (namespace `Runic::RenderData`): plain, header-only structs shared by the Client's extractors, the Renderer and the debug tools, included as `#include "RenderData/<Name>.hpp"`. | CORE-3 (slice 2), CORE-4 (slice 22), CORE-5 (slice 25a), CORE-6 (slice 42a), CORE-7 (slice 44+) |
| [`Source/Errors/`](Source/Errors/README.md) | `Result` and asserts: how a Runic function reports failure without exceptions crossing module boundaries. | CORE-1 (slice 1) |
| [`Source/Logging/`](Source/Logging/README.md) | Logging hooks: a sink the host plugs in. | CORE-1 (slice 1) |
| [`Source/Time/`](Source/Time/README.md) | Time types and conversions: integer ticks or double seconds from one monotonic clock, never accumulated floats. | CORE-1 (slice 1) |
| [`Source/Math/`](Source/Math/README.md) | The world-space types on Runic::Math (the math types moved there with MATH-1, slice 0): `Public/WorldSpace.hpp` (WorldPosition and WorldDelta in 64-bit double, ToLocal to 32-bit). | CORE-1 (slice 1) |
| [`Source/RenderData/`](Source/RenderData/README.md) | The code behind `Public/RenderData/` (namespace `Runic::RenderData`): the double-buffered RenderFrame, DebugGeometry and the debug-draw API that turns shapes into lines and triangles, then each render-data kind as the package that first needs it adds it (mesh, skinned, anchors; lights, environment, volumes; water and field grids; effects). | CORE-3 (slice 2), CORE-4 (slice 22), CORE-5 (slice 25a), CORE-6 (slice 42a), CORE-7 (slice 44+) |
| [`Source/Memory/`](Source/Memory/README.md) | Memory utilities: fixed-capacity containers for allocation-free paths (ring buffers, small vectors; CORE-1, header-only in `Public/`) and the per-tick arenas and per-worker buffers the simulation phases write into (CORE-2: `TickArena.cpp`; `PerWorker` is header-only). | CORE-1 (slice 1), CORE-2 (slice 3) |
| (header-only, `Public/`) | The thread-crossing primitives: `Task`, `SpscQueue`, `MpscQueue` and `kCacheLineBytes` (`CacheLine.hpp`); the concurrency note in `ARCHITECTURE.md`. | CORE-1 (Phase A, slice 1) |
| (header-only, `Public/`) | Godot's RID and its pools (`Rid.hpp`, `RidOwner.hpp`: RID, RID_Owner, RID_PtrOwner, and RunicDocs' typed handles), its `PagedAllocator`, `SpinLock` and the hash functions the device calls (`PagedAllocator.hpp`, `SpinLock.hpp`, `HashFunctions.hpp`), derived from Godot's core/templates; Godot's half floats (`HalfFloat.hpp`, from core/math/math_funcs.h). | REN-6 (Phase B, slice 14b) |
| [`Source/Crypto/`](Source/Crypto/README.md) | Godot's CryptoCore (`Public/CryptoCore.hpp`): hashes, AES, random bytes and base64 on Mbed TLS (Godot 4.8's own version, its light configuration), the OS's entropy and the hash texts of Godot's String. | REN-6 (Phase B, slice 14b) |
| [`Source/Image/`](Source/Image/README.md) | Godot's Image (`Public/Image.hpp`): its formats, levels, conversions, mipmaps, resizing, detection, import fixes, filling, the 3D validation, the quarter turn, and its codec hooks as a table the caller passes (the Importer's compressors, the Renderer's decompressors). | IMP-1, IMP-3 (in the Importer); REN-6 (Phase B, slice 14b) moved it here |
| (generated, build folder) | The engine's version and commit (`Public/EngineVersion.hpp`): `Generated/EngineVersion.cpp`, written by the module's `CMakeLists.txt` at every build (the commit read with git), as Godot's build writes `version_hash.gen.cpp`; not derived from Godot's code (decision D81). | REN-6 (Phase B, slice 14b) |
| [`Source/CpuTimeline/`](Source/CpuTimeline/README.md) | The CPU timeline: zones from `RUNIC_ZONE` per thread and per frame, and Tracy for detailed captures; development builds only. | DEV-4 (slice 6) |
| [`Source/Config/`](Source/Config/README.md) | Process configuration: typed settings read once at start from defaults, the module's JSON settings file (checked against its schema) and the command line (`--key=value`), in that order of precedence; no environment variables; an unknown key or a bad value is reported with its source. | CORE-8 (slice 3; reworked in slice 6) |
| [`Source/WorkerPool/`](Source/WorkerPool/README.md) | The worker pool every simulation runs its phases on; Jolt's job system is adapted onto it inside Physics (PHYS-4), so no library owns threads. | CORE-2 (slice 3) |
| [`Source/Metrics/`](Source/Metrics/README.md) | The metrics registry: per-tick timings and counters per clock domain. | CORE-2 (slice 3) |
| [`Source/DebugStreams/`](Source/DebugStreams/README.md) | The debug-stream registry where modules publish traces; the AttachChannel streams them to the RunicEditor's live attach. | CORE-2 (slice 3) |
| `Tests/` | GoogleTest tests, registered with CTest; one test executable per module. | every package |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract: purpose, public API, ownership, allowed and forbidden dependencies, threading, work packages and their status. | exists (CORE-1 contract) |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call, linking Runic::Math PUBLIC (which carries `GLM_FORCE_EXPLICIT_CTOR`), and the platform's thread library (CORE-2). | exists (CORE-1 contract) |

### Planned folders

Not created yet: each folder appears with the package that fills it, which takes the folder's README from the `layout` branch (`git checkout origin/layout -- Engine/Foundation/Core/<folder>/README.md`), so the planned layout never moves (decided 2026-11-14).

| Folder | Holds | Packages |
| --- | --- | --- |
| `Source/Ids/` | The plain ID types every module and process shares: GlobalEntityId, GlobalPlayerId, SimulationId, WorldId (one seamless world: every place reachable without a loading screen), InstanceId (one copy of a world), TickId, AuthorityEpoch, and value types other modules give meaning to (AssetId, WaterBodyId, FieldId, WidgetId). | CORE-1 (slice 1) |

- `Public/RenderData/` is the one public subfolder the architecture defines: RenderData is a separate folder and namespace (`Runic::RenderData`) inside Core, included as `#include "RenderData/RenderFrame.hpp"`. Everything else in `Public/` is flat.
- `Public/WorldSpace.hpp` (WorldPosition, WorldDelta, ToLocal) lives in Core so every module can use 64-bit positions without linking World; CORE-1 adds it (decided 2026-11-12).

## How the folders fill

CORE-1 (slice 1) wrote `ARCHITECTURE.md`, `CMakeLists.txt`, nine public headers (`PlainIds.hpp`, `Result.hpp`, `Assert.hpp`, `Log.hpp`, `Time.hpp`, `Math.hpp` (moved to Runic::Math in slice 0), `WorldSpace.hpp`, `FixedRingBuffer.hpp`, `FixedVector.hpp`), `Source/Errors`, `Source/Logging`, `Source/Time`, `Source/Math` and the tests in `Tests/`. CORE-3 (slice 2) adds `Public/RenderData/` (six headers) and `Source/RenderData/`, with their tests. CORE-2 (slice 3) adds five public headers (`WorkerPool.hpp`, `PerWorker.hpp`, `TickArena.hpp`, `MetricsRegistry.hpp`, `DebugStreamRegistry.hpp`) and `Source/WorkerPool`, `Source/Memory`, `Source/Metrics` and `Source/DebugStreams`, with their tests. CORE-8 (slice 3) adds `ProcessConfig.hpp` and `Source/Config`, with its tests; Phase A's slice 6 reworks them to JSON settings files and `--key=value` (yyjson, private), and DEV-4 adds `CpuTimeline.hpp` and `Source/CpuTimeline` (Tracy, development builds only), with their tests. Slice 5 adds `RenderData/ShapeInstances.hpp` and `Source/RenderData/ShapeInstances.cpp` (shape instances, an addition GDB-3 needs), with their tests, and `RenderInstanceId` to `PlainIds.hpp`. Slice 8 adds `RenderData/DebugMeshes.hpp` and `Source/RenderData/DebugMeshes.cpp`
(cached debug meshes, which GDB-4 needs), mesh instances in `DebugGeometry`, the RenderFrame's `physics` geometry and
`DebugMeshId`, with their tests. `Source/Ids` has no folder: CORE-1's part of that subsystem is header-only (ARCHITECTURE.md › Where the code lives). The later Core packages create the other folders, each with its README from the `layout` branch, so the planned layout never moves (decided 2026-11-14); a package writes inside this module's folder only, and reports any change another module needs instead of making it.

## Sources

The catalog row and package slices were read from RunicDocs › Architecture (as of 2026-11-13). When RunicDocs and this file disagree, RunicDocs wins.

- RunicDocs › Architecture › Repositories, build targets and processes › Engine modules
- RunicDocs › Architecture › World space coordinates, cells and activation (Engine) — WorldSpace.hpp and the type rule
- RunicDocs › Architecture › Render data, extraction and world UI (Engine, Game) › RenderData in Core
- RunicDocs › Architecture › Debug drawing (Engine) › Debug-draw API
- RunicDocs › Architecture › Simulation core clock and threads (Engine) — the worker pool
