# Runic::Core — module contract

Group: Foundation · Headless: **yes** · Target: `Runic::Core` (`runic_core`) · Packages: CORE-1 to CORE-8

Source: RunicDocs › Architecture › Repositories, build targets and processes (Engine modules); Modules, work packages
and the implementation contract (CORE-1); World space coordinates, cells and activation (Which values are 64-bit);
Application and LayerStack (Implementation rules); Simulation core clock and threads; Render data, extraction and world
UI (RenderData in Core); Debug drawing (Engine); Concurrency and names (Engine). Status: **CORE-1 implemented** (v4's
slice 1, and Phase A's slice 1: the thread-crossing primitives `Task`, `SpscQueue` and `MpscQueue` and the
concurrency note below); **CORE-3 implemented** (v4's slice 2; reviewed in Phase A's slice 5 against RunicDocs and
kept: the three-slot frame exchange, DebugGeometry's two streams per batch and primitive, every DebugDraw shape as lines
and triangles, the cached debug meshes; its first reader is REN-4's debug layer): the RenderData headers,
`Source/RenderData/` and their acceptance tests, which pass with GCC and Clang (and under ThreadSanitizer for the frame
exchange). **CORE-2 implemented** (slice 3, on the preview
branch `preview/slices-3-11`; reviewed in Phase A's slice 6 and kept): the worker pool, the metrics and debug-stream registries, the per-tick arena and the
per-worker buffers, with their acceptance tests. **CORE-8 reworked** (Phase A, slice 6, to RunicDocs v5's
decision of 8 December 2026: JSON with a schema, `--key=value`, no environment variables; the preview's slice 3 had
a `key = value` file, `RUNIC_CFG_` variables and `--set`): process configuration, with its acceptance tests. **Shape instances added** (slice 5, same branch; an interface addition the
plan does not list): `RenderInstanceId` and the RenderFrame's shape instances, which the presenter keeps between
frames. The owner kept them (RunicDocs › Decisions log › Render instances in Core, 10 December 2026): they are the
instance kind REN-5's presenter shows until CORE-4's mesh instances; Phase A's slice 8 puts each in a render cell. **Cached debug meshes added** (slice 8, same branch; CORE-3's "cached debug meshes",
which slice 2 left for their first user, the physics geometry layer): `DebugMeshId`, the `DebugMeshLibrary` a frame
stream shares, mesh instances in `DebugGeometry`, and the RenderFrame's own `physics` geometry. The folder map
is [README.md](README.md); the slice briefs are [RunicEngine#144](https://github.com/PedroVicente98/RunicEngine/issues/144)
(slice 1) and [RunicEngine#145](https://github.com/PedroVicente98/RunicEngine/issues/145) (slice 2), the plans
[RunicEngine#9](https://github.com/PedroVicente98/RunicEngine/issues/9) (CORE-1) and
[RunicEngine#18](https://github.com/PedroVicente98/RunicEngine/issues/18) (CORE-3). Slice 3's brief and walkthrough
are `preview/slice-03-fixed-step-clock.md` (in the git history); slice 5's, which explains the
addition, are `preview/slice-05-moving-entities.md` (in the git history); slice 8's, for the
cached meshes, `preview/slice-08-physics-view.md` (in the git history). **CPU timeline added**
(Phase A, slice 6; DEV-4's interface change, made here because every thread of every process records zones and
Runic::DevOverlay, DEV-4's module, is a development-only presentation module no server links): `CpuTimeline.hpp`, the
`RUNIC_ZONE` macro, Tracy in development builds, and `WorkerPoolSpec::timeline`.

## Purpose

The Engine's vocabulary: the types every module and every process shares. Plain IDs that cross processes, `Result`
and asserts for failure, logging hooks a host plugs into, one monotonic clock with exact tick arithmetic, the 32-bit
the 64-bit world-space types on Runic::Math and their type rule, fixed-capacity containers for paths that must
not allocate, and RenderData: the plain frame the client extracts and only the Renderer reads, starting with debug
geometry and the debug-draw API (CORE-3). CORE-2 adds what a simulation runs on: the worker pool that owns every
simulation thread, the metrics registry and the debug-stream registry a process records into, and the per-tick arenas
and per-worker buffers its phases write into. CORE-8 adds process configuration: the typed settings a process reads
once at start from its defaults, each module's JSON settings file and the command line, never the environment. Later packages add more RenderData
kinds (CORE-4 to CORE-7).

## Public API

Namespace `Runic::Core` (slice 1 decision D2, 2026-11-14): other modules write `Core::WorldPosition`. RenderData is the
one subfolder and namespace inside Core that RunicDocs defines (`Public/RenderData/`, `Runic::RenderData`). Headers are
included by their path under `Public/` (`#include "WorldSpace.hpp"`, `#include "RenderData/RenderFrame.hpp"`).

| Header | Holds | Since |
| --- | --- | --- |
| `PlainIds.hpp` | `Id<Tag, Rep>` (a distinct type per kind, explicit from its integer, `kInvalidValue` (0) invalid, ordered, hashable); 64-bit `GlobalEntityId`, `GlobalPlayerId`, `AssetId`; 32-bit `SimulationId`, `WorldId`, `InstanceId`, `WaterBodyId`, `FieldId`, `WidgetId`; 64-bit `RenderInstanceId` (slice 5 addition) and `DebugMeshId` (slice 8 addition); the counters `TickId` (64-bit, from `kFirstTick`) and `AuthorityEpoch` (32-bit, from `kFirstEpoch`) | CORE-1 |
| `Result.hpp` | `Error` (a message), `Fail`, `Result<T>`, `Result<void>` | CORE-1 |
| `Assert.hpp` | `RUNIC_ASSERT`, `RUNIC_ASSERT_MSG`, `RUNIC_ASSERTS_ENABLED`; `AssertFailure`, `AssertHandler`, `SetAssertHandler`, `FailAssert` | CORE-1 |
| `Log.hpp` | `LogLevel`, `LogRecord`, `LogSink`, `SetLogSink`, `SetMinimumLogLevel`, `MinimumLogLevel`, `IsLogLevelEnabled`, `WriteLog`, `Log`, `kMaxLogLineBytes`, `LogLevelName` and the names in `LogLevelNames`, the `RUNIC_LOG_*` macros | CORE-1 |
| `Time.hpp` | `Duration` (`std::chrono::nanoseconds`), `MonotonicClock`, `TimePoint`, `MonotonicNow`, `ToSeconds`, `FromSeconds`, `TickRate`, `kMasterTicksPerSecond` (60) | CORE-1 |
| `WorldSpace.hpp` | `WorldPosition`, `WorldDelta`, their operators, `DistanceSq`, `ToLocal`, `kMaxLocalOffsetM` | CORE-1 |
| `FixedRingBuffer.hpp` | `FixedRingBuffer<T, N>` | CORE-1 |
| `FixedVector.hpp` | `FixedVector<T, N>` | CORE-1 |
| `CacheLine.hpp` | `kCacheLineBytes` (64): the alignment of data different threads write | CORE-1 (Phase A) |
| `Task.hpp` | `Task`: a move-only callable stored inline (`kTaskInlineBytes`, 64); a larger callable does not compile, so a task never allocates | CORE-1 (Phase A) |
| `SpscQueue.hpp` | `SpscQueue<T, Capacity>`: one producer thread, one consumer thread, elements inline; `TryPush`, `TryPop`, `DrainInto`, `SizeApprox` | CORE-1 (Phase A) |
| `MpscQueue.hpp` | `MpscQueue<T>`: any thread pushes, one thread drains; capacity rounded up to a power of two and allocated at construction; `TryPush`, `TryPop`, `DrainInto(sink, limit)`, `Capacity` | CORE-1 (Phase A) |
| `CpuTimeline.hpp` | `kDefaultZonesPerThreadFrame`, `CpuTimelineSpec`, `CpuZone`, `CpuThreadZones`, `CpuFrame`, `CpuTimeline` (`ThreadScope`, `EndFrame`, `LatestFrame`, `StartTracy`, `TracyRunning`), `Detail::ZoneScope`, `Detail::TracyZoneStorage`, the macro `RUNIC_ZONE(name)` and `RUNIC_DEVELOPMENT_BUILD` (defined by the target: 1 in development builds, 0 in shipping ones, where `RUNIC_ZONE` compiles to nothing) | DEV-4 (slice 6) |
| `WorkerPool.hpp` | `WorkerIndex`, `kDrivingWorker`, `kSingleWorker`, `kMaxWorkers`, `kDefaultJobQueueCapacity`, `kMaxParallelChunks`, `Job`, `JobGroup` (the barrier's counter), `WorkerPoolSpec`, `ChunkRange`, `WorkerPool` (`Submit`, `Wait`, `ParallelFor`, `CurrentWorker`, `WorkerCount`, `JobsRunBy`, `JobsRunInline`) | CORE-2 |
| `PerWorker.hpp` | `PerWorker<T>` (one `T` per worker slot, each on its own cache lines), `kCacheLineBytes` | CORE-2 |
| `TickArena.hpp` | `TickArena` (`Allocate`, `AllocateArray`, `Create`, `Reset`, `UsedBytes`, `ReservedBytes`, `BlockCount`), `kDefaultArenaBlockBytes` | CORE-2 |
| `MetricsRegistry.hpp` | `MetricKind`, `MetricDescription` (name, clock-domain label, help), `kNoMetricDomain`, `CounterId`, `GaugeId`, `TimingId`, `TimingSnapshot` (`Mean`, `Percentile`), `MetricSnapshot`, `MetricsRegistry` (`AddCounter`, `AddGauge`, `AddTiming`, `Increment`, `Add`, `Set`, `Record`, `Count`, `Capacity`, `Read`), `ScopedTiming`, `kDefaultMetricCapacity`, `kTimingBuckets`, `kFirstTimingBucket`, `TimingBucketLimit` | CORE-2 |
| `ProcessConfig.hpp` | `ConfigSource`, `ConfigSourceName`, `SettingKind`, `BoolSetting`, `IntSetting`, `TextSetting`, `IntRange`, `ConfigProblem`, `ConfigInputs`, `SettingInfo`, `ProcessConfig` (`DeclareBool`, `DeclareInt`, `DeclareText`, `Load`, `LoadForProcess`, `IsLoaded`, `Problems`, `Get`, `SourceOf`, `Count`, `Describe`, `Modules`), `SettingsFile`, `kSettingsFolderFlag` (`--settings`), `kSettingFlagPrefix` (`--`), `kSettingsFileExtension` (`.json`), `kConfigTrue`, `kConfigFalse` | CORE-8 |
| `Rid.hpp` | `Rid` (Godot's RID whole: the pool's index in the low 32 bits, its validator in the high 32; `IsValid`, `IsNull`, `GetLocalIndex`, `FromUint64`, `GetId`, ordered, Godot's hash), `RidHash`, `kRidLocalIndexMask`, `kRidValidatorShift`, and `TypedRid<Tag>` (RunicDocs' typed handle: a `Rid` that names its kind, explicit from a `Rid`, a `Rid` wherever Godot takes any id) | REN-6 (Phase B, slice 14b) |
| `RidOwner.hpp` | Godot's `RID_Alloc`, `RID_Owner` and `RID_PtrOwner` whole, as `RidAllocBase`, `RidAlloc<T, kThreadSafe>`, `RidOwner<T, kThreadSafe>`, `RidPtrOwner<T, kThreadSafe>` (`MakeRid`, `AllocateRid`, `InitializeRid`, `GetOrNull`, `Owns`, `Free`, `GetRidCount`, `GetOwnedList`, `FillOwnedBuffer`, `SetDescription`; `Replace` for pointers): chunks that never move, a free list, a validator per element; `kRidDefaultChunkByteSize`, `kRidDefaultMaximumElements` | REN-6 (Phase B, slice 14b) |
| `PagedAllocator.hpp` | Godot's `PagedAllocator` whole (`core/templates/paged_allocator.h`): objects allocated in pages of a power-of-two size and their slots reused, thread-safe on request (a `SpinLock`); the Vulkan driver's resources live in one. With Godot's `get_shift_from_power_of_2` and `nearest_power_of_2_templated` (`GetShiftFromPowerOf2`, `NearestPowerOf2Templated`). |
| `SpinLock.hpp` | Godot's `SpinLock` (`core/os/spin_lock.h`): an atomic flag spun on with the CPU's pause, padded to a cache line. |
| `HashFunctions.hpp` | The part of Godot's `hashfuncs.h` the derived code calls: `HashMurmur3One32`, `HashMurmur3One64`, `HashFmix32` and Godot's seed, with Godot's values (the render device's uniform set and framebuffer keys). |
| `CryptoCore.hpp` | Godot's `CryptoCore` whole (`core/crypto/crypto_core.h`): `Initialize` and `Finalize` (once per process: the entry point calls them, D80), `Md5Context`, `Sha1Context`, `Sha256Context` (`Start`, `Update`, `Finish`), `AesContext` (`Setup` with a mode and a cipher, `Update`, `Finish`), `GenerateRandom`, `B64EncodeStr`, `B64Encode`, `B64Decode`, `Md5`, `Sha1`, `Sha256`, `EncryptCfb`, `DecryptCfb`; Godot's errors as `Result` with Godot's text. Beside it: `GetEntropy` (Godot's `OS::get_entropy`), `HexEncodeBuffer`, `Md5Text`, `Sha1Text`, `Sha256Text` and their `...Buffer` forms (Godot's String helpers); `kMd5HashSize`, `kSha1HashSize`, `kSha256HashSize`, `kAesIvSize` |
| `Image.hpp` | Godot's `Image` (`core/io/image.h`; IMP-1 and IMP-3 wrote it in the Importer, REN-6 moved it here, D91): `ImageFormat` (Godot's 49 formats in its order) and the format functions (`ImageFormatName`, `FormatPixelSize`, `FormatBlockSize`, `FormatPixelsShifted`, `IsFormatCompressed`, `RequiredMipmaps`, `ImageDataSize`), `MipmapLevel`, `Image` (`Create`, `FromData`, the size, format and levels, `Convert`, `GenerateMipmaps`, `ClearMipmaps`, `Normalize`, `Resize` and `ResizeToPo2` with Godot's filters, `DetectAlpha`, `DetectUsedChannels`, the import fixes, `Compress`, `CompressFromChannels`, `Decompress`, `Fill`, `ConvertRaRgba8ToRg`, `Rotate90` with `ClockDirection`, `PixelAt`, `SetPixel`, `SetData`; static `Validate3dImage`, `Get3dImageValidationErrorText`, `GetImageMipmapOffset`, `GetImageMipmapOffsetAndDimensions`), `Image3DValidateError`, and `ImageCodecs`: Godot's codec hooks as a table the caller passes (D93), the compressors' from the Importer, the decompressors' from the Renderer |
| `HalfFloat.hpp` | Godot's half floats (`core/math/math_funcs.h`; REN-6, D98): `HalfbitsToFloatbits`, `HalfptrToFloat`, `HalfToFloat` and `MakeHalfFloat`, exactly Godot's (`make_half_float` truncates, flushes what a half cannot hold normalized to +0 and saturates to infinity), which Godot's Image and texture storage use |
| `EngineVersion.hpp` | `EngineVersionNumber` (RunicEngine's project version, such as "0.1.0": Godot's `GODOT_VERSION_NUMBER`) and `EngineVersionHash` (the commit the build comes from, git's 40 hexadecimal digits, empty outside a git checkout: Godot's `GODOT_VERSION_HASH`); written into the build folder at every build (`runic_core_engine_version`), so a new commit changes the hash without configuring again; the Renderer's shader cache hashes them as Godot's does (D81) |
| `DebugStreamRegistry.hpp` | `DebugStreamSpec`, `DebugStreamId`, `DebugRecordRead`, `DebugStreamInfo`, `DebugStreamRegistry` (`Add`, `SetEnabled`, `IsEnabled`, `Publish`, `Read`, `Count`, `IdAt`, `Find`, `Describe`), `kFirstDebugRecord`, `kDefaultDebugStreamCapacity`, `kDefaultDebugStreamBytes` | CORE-2 |

RenderData (`Public/RenderData/`, namespace `Runic::RenderData`): plain data, no Flecs, Jolt or Godot types, and
camera-relative floats under one 64-bit origin per frame.

| Header | Holds | Since |
| --- | --- | --- |
| `RenderData/Color.hpp` | `PackedColor` (a 32-bit color whose bytes in memory are R, G, B, A), `PackABGR`, `RedOf`, `GreenOf`, `BlueOf`, `AlphaOf`, `WithAlpha`, `kOpaqueAlpha`, `kHalfAlpha`, and the debug palette `kDebugPredicted`, `kDebugAuthoritative`, `kDebugHarmful`, `kDebugBeneficial`, `kDebugPhysics`, `kDebugQuery`, `kDebugInactive`, `kDebugText` | CORE-3 |
| `RenderData/Camera.hpp` | `Camera` (position relative to the frame's origin, rotation, vertical field of view, near and far planes; Godot's defaults), `LookAt` | CORE-3 |
| `RenderData/DebugGeometry.hpp` | `DebugBatch` (`WorldDepth`, `Overlay`), `DebugPrimitive` (`Lines`, `Triangles`), `DebugGeometryCapacity`, `DebugText`, `DebugGeometry` (per batch and primitive a positions array and a colors array, texts and their bytes; a fixed capacity, adds past it dropped and counted) | CORE-3 |
| `RenderData/DebugDraw.hpp` | `DebugDraw` (line, ray, arrow, AABB, OBB, circle, sphere, cylinder, capsule, cone, arc sector, arc volume, XZ grid, text, filled triangle) and each shape's cost: the `kMin*Segments`, the part counts (`kNoLines` for a shape with no size) and the `*Lines` functions; `kNoInnerRadius` and `kGridHeightM` | CORE-3 |
| `RenderData/RenderFrame.hpp` | `RenderFrame` (number, 64-bit origin, camera, debug geometry) | CORE-3 |
| `RenderData/RenderFrameExchange.hpp` | `RenderFrameExchange` (`WriteFrame`, `Publish`, `ReadNewest`, `PublishedFrames`) | CORE-3 |
| `RenderData/DebugMeshes.hpp` | `DebugMesh` (line and triangle streams in the mesh's own space), `DebugMeshLibrary` (`Put`, `Remove`, `Contains`, `Count`, `Revision`, `Snapshot`; thread-safe); `DebugMeshInstance`, `DebugGeometryCapacity::meshInstances` (`kDefaultMeshInstanceCapacity`, 4,096), `DebugGeometry::AddMeshInstance`, `MeshInstances`, `DroppedMeshInstances` in `DebugGeometry.hpp`; `RenderFrame::physics` and `RenderFrameCapacity::physics`; `RenderFrameExchange::Meshes` | slice 8 addition |
| `RenderData/ShapeInstances.hpp` | `ShapeKind` (`Box`, `Sphere`, `Capsule`, `Cylinder`), `ShapeInstance` (ID, kind, color, render cell and the offset inside it, rotation, size), `ShapeInstanceList` (the instances, their revision and base revision, whether the layout changed, the indices that changed, the dropped count), `ShapeInstanceWriter` (`Begin`, `Add` at a world position, which it turns into a cell and an offset, `End`), `kDefaultShapeInstanceCapacity` (65,536); `RenderFrame::shapes`, `RenderFrameCapacity` and the exchange's constructor from it; `Core::RenderInstanceId` in `PlainIds.hpp` | slice 5 addition |
| `RenderData/RenderCell.hpp` | `RenderCell` (an int32 cell of the render grid), `kRenderCellSizeM` (64 m, from the world's origin), `CellOf`, `CellCorner`, `OffsetInCell` | slice 8 (REN-5) |

**Math (since MATH-1, slice 0):** Core defines no math types. `WorldSpace.hpp` and the RenderData headers use
Runic::Math's (`Math::Vec3`, `Math::Quat`, …), and Runic::Math carries GLM (its approved public exception) and the PUBLIC
`GLM_FORCE_EXPLICIT_CTOR`, so a 64-bit vector never becomes a 32-bit one implicitly. Before slice 0 these types were
Core's (`Core::Vec3`); every use was renamed.

**The type rule:** a place in the world is a `WorldPosition` and a difference between places a `WorldDelta`, both
64-bit; directions, velocities, sizes, rotations, local offsets and shapes are 32-bit. Defined: P − P → D, P ± D → P,
D ± D → D, D × double → D, P + Vec3 → P. Not defined, so they do not compile: P + P, P × double, and any conversion of
a `WorldPosition` or a `WorldDelta` to `Vec3`. `ToLocal` is the only way down to 32 bits and asserts that the offset is
under `kMaxLocalOffsetM` (10 km, where the float step is about 1 mm).

## Owns

- The CPU timeline (DEV-4): a zone from `RUNIC_ZONE` to the end of its scope, recorded per thread into the timeline the
  thread joined (`ThreadScope`) and sent to Tracy once a program started it; `EndFrame` closes a frame. A thread that
  joined no timeline records nothing; a zone's name is a string literal. Tracy is built so that nothing of it runs
  until `StartTracy` (no thread, no socket); then it listens on localhost only and sends zones only while the Tracy
  profiler is connected.
- The meaning of the plain ID types: their widths, the invalid value, comparison and hashing; not their values.
- The world-space types and the type rule, with `ToLocal` as the only way to 32 bits.
- The process's one monotonic clock and the exact arithmetic of a fixed tick rate.
- Three process-wide hooks the host sets at start: the log sink, the minimum log level and the assert handler.
- Godot's RID pools (REN-6): validators drawn from one process-wide counter, so an id from one pool is never another pool's, and a freed id never resolves again.
- Godot's Image (REN-6, D91): what an image's bytes mean in each format, where every level starts, and how the codec
  hooks are reached (a table the caller gives, never a global, D93); not the codecs themselves.
- The RenderData types and their rules: plain data; debug geometry and the camera as floats relative to the frame's
  64-bit origin; instances as a render cell and a float offset inside it (slice 8), so they never follow the camera;
  debug vertices in
  the layout Godot uploads (3 floats per position, colors as the bytes R, G, B, A), and the hand-over of frames from
  one thread to another without a lock.
- The debug-draw API: how each shape becomes lines and triangles, and what it costs.
- Shape instances (slice 5): what makes a shape changed (its place in the world, rotation, size, color or kind, never
  a new frame origin), and the revision rule: equal revisions mean the same shapes in the same places, and a list's
  `Changed()` is complete only for a reader that applied its base revision.
- The worker pool: the only threads the Engine creates for simulation work, the worker slots (two jobs that run at the
  same time never share one) and the barrier. A pool of one worker creates no thread.
- The form of a metric (a counter, a gauge or a timing with a histogram, labelled with a clock domain) and of a debug
  stream (records of bytes with a sequence number, kept in a ring), and that recording never allocates.
- The per-tick arena's promise: `Reset` returns nothing to the system.
- How a process is configured: the order of precedence (default, settings file, command line); the settings files
  (one JSON object per module, named after the keys' first word, `<module>.json` in the folder `--settings` names; a
  nested object is a deeper key; bool, whole number and string are JSON's types), checked against the declared
  settings, which are their schema; the command line's `--key=value` (`--simulation.workers=4`); that nothing comes
  from environment variables; how a value of each kind is written; and that every problem is reported with its
  source, all at once.

## Does not own

- ID values: the Game's data, the Cooker and the services give them (the accounts service issues `GlobalPlayerId`),
  and World's registry says what each `WorldId` is (WORLD-1). Content IDs are Runic::Content (CNT-1).
- Where log lines go (the host: APP-1's entry point) and what happens after an assert beyond the default abort.
- Simulation and frame time: `TickContext`, the clock domains and `DomainTickCount` are Runic::Simulation (SIM-1);
  `FrameTime` is Runic::Application (APP-1). Core gives them `Duration`, `TimePoint` and `TickRate`.
- Region-local origins and cell keys (Runic::Spatial, WORLD-1); camera-relative conversion and what goes into a frame
  (Runic::Client, CLI-1).
- Drawing render data: uploads, materials, toggles and the development overlay are Runic::GodotBridge (GDB-2); which
  system draws what, beyond the palette's meanings, is each system's.
- Which metrics and streams exist and what they mean: each module registers its own (the Simulation its clock
  domains, SIM-1). The clock-domain labels are the Simulation's; Core only stores them.
- Publishing metrics (the Platform's exporter, PBND-3) and sending debug streams to the RunicEditor (the Diagnostics
  layer, NET-7): Core only keeps what was recorded and lets them read it.
- What runs on the pool and in which order: phases and their merges are Runic::Simulation (SIM-2, SIM-3); Jolt's job
  system is adapted in Runic::Physics (PHYS-4). The worker count is a setting the program reads (CORE-8, SIM-1).
- Which settings exist: each module declares its own through a function the program calls before it loads the
  configuration (the Simulation's worker count, SIM-1). What a program does when the configuration has a problem (it
  logs the error and stops) is the program's.
- The rest of the command line: flags such as `--quit-after` are Runic::Application's `CommandLine`; the configuration
  reads only `--settings` and the arguments `--<module>.<name>=…` (a key always has a dot) and leaves every other
  argument alone.
- Everything of the later Core packages: the RenderData kinds of CORE-4 to CORE-7.

## Allowed dependencies

Catalog row: Runic::Math (PUBLIC: the world-space and RenderData headers use its types). Third parties: yyjson
(PRIVATE, CORE-8: the settings files' JSON; pinned in `cmake/Dependencies.cmake`; no yyjson type in a public header),
Mbed TLS 4.1.2 (PRIVATE, REN-6, decision D79: Godot's CryptoCore; Godot 4.8's own version, built from the official
release file as Godot's light core build, an object library whose objects join Core's archive; no Mbed TLS type in a
public header: `CryptoCore.hpp` holds its contexts as `void *`, as Godot's does) and the C++ standard library, with the platform's thread library where it is a separate one (`Threads::Threads`,
PUBLIC, for the worker pool). GLM reaches Core only through Math.

Tracy (PRIVATE, DEV-4, development builds only: linked when `RUNIC_ENGINE_DEVELOPMENT` is ON, marked development so
the shipping check proves no shipping executable reaches it; no Tracy type in a public header) is the other third
party of the row. `GetEntropy` links the operating system's random source where it is a separate library (`bcrypt` on
Windows, the Security framework on macOS).

## Forbidden dependencies

Every Runic module (Core is the bottom of the Engine); every other third-party library; Godot and platform SDKs; any
I/O except the default log sink's writes to stderr and `ProcessConfig::LoadForProcess`, which reads the settings files
once, at start. Environment variables are never read.

## Threading and tick model

- `CpuTimeline`: any thread records zones into its own buffer (a mutex only it and `EndFrame` take; recording never
  allocates); a thread-local pointer says which buffer is the calling thread's, the one per-thread state the macro
  needs, since a zone names no timeline. `EndFrame` and `LatestFrame` are thread-safe; one thread calls `EndFrame`.
  Every `ThreadScope` ends before its timeline.
- The value types (IDs, `Result`, time types, math and world-space types) have no thread rules of their own.
- `FixedRingBuffer` and `FixedVector` are not thread-safe: one owner at a time.
- `Task` is not thread-safe; it is moved from one thread to another through a queue.
- `SpscQueue`: exactly one producer thread and one consumer thread for its lifetime. `MpscQueue`: any number of
  producer threads, exactly one consumer thread. Neither blocks or allocates after construction; a pop may miss a
  value whose producer has claimed a slot but not finished writing it, and sees it at the next pop.
- `SetLogSink` and `SetAssertHandler` are called at start, before other threads exist. The sink runs on the thread
  that logs, so a sink several threads use must be thread-safe. `SetMinimumLogLevel` and `IsLogLevelEnabled` are
  thread-safe. `MonotonicNow` is thread-safe.
- `RenderFrameExchange`: one writer thread (`WriteFrame`, `Publish`) and one reader thread (`ReadNewest`), which may
  be the same thread; each call is one lock-free atomic exchange, so neither side waits. `PublishedFrames` is
  thread-safe. `DebugGeometry` and `DebugDraw` are not thread-safe: one writer per geometry.
- `WorkerPool`: one thread at a time drives a pool from outside (the simulation thread: `Submit`, `Wait`,
  `ParallelFor`), and running jobs may submit and wait too. The driving thread is worker 0 and runs jobs while it
  waits; the pool's threads are workers 1 to N − 1. `Wait` is the barrier: it returns when the group's last job has
  finished. A job never blocks on anything but a nested `Wait`. `Submit` and `Wait` never allocate; a full queue runs
  the job on the submitting thread.
- `PerWorker<T>` gives each worker slot its own `T`, so a parallel phase writes without a lock; the owner reads the
  slots in order after the barrier. `TickArena` is not thread-safe: one user at a time, one arena per worker in a
  parallel phase.
- `MetricsRegistry` and `DebugStreamRegistry`: registration is thread-safe and happens at start (it allocates).
  Recording a metric is lock-free from any thread. Publishing to a debug stream takes that stream's short lock, and
  only when the stream is enabled: a disabled stream costs one atomic load. Reading is thread-safe.
- `ProcessConfig`: settings are declared and loaded at start, on one thread, before anything reads them; after
  `Load` it never changes, so every thread may read it. `LoadForProcess` reads a file: it runs at start, never in a
  tick.
- Nothing in Core blocks outside a barrier, and nothing allocates on a hot path: a log line is formatted into a stack
  buffer of `kMaxLogLineBytes`, the fixed containers store their elements inline, `DebugGeometry` allocates its arrays
  once, at construction, the pool's queue and the registries' slots are allocated at construction, and an arena keeps
  its blocks across ticks.

## Concurrency note

RunicDocs › Concurrency and names defines how work crosses threads; the Engine-wide design, with every thread and
five game operations end to end, is the threading design of Phase A (artifact "Runic Desenho de threads", version 2,
10 December 2026; its decisions P1, P2 and P4 are provisional until the owner's review at the end of Phase A). The
rule: every thread has one owner, and what crosses threads goes through one of six forms, each named for how it
crosses.

| Form | Type | Methods | Example |
| --- | --- | --- | --- |
| Work for the main thread | `Application::MainThreadQueue` over `MpscQueue<Task>` (APP-1) | `Post` from any thread, `Drain` at the EndOfFrame | a loaded asset handed to presentation |
| One flow between two fixed threads | `SpscQueue<T, N>` | `TryPush`, `TryPop`, `DrainInto` | network thread to the tick; the I/O thread to Streaming |
| Many producers, one consumer | `MpscQueue<T>` | `TryPush`, `DrainInto` | the MainThreadQueue's storage |
| The latest value only | `...Exchange` (three slots) | `Publish`, `AcquireLatest` | `RenderFrameExchange` (CORE-3) |
| A deferred list on one thread | `CommandList`, deferred layer changes | none needed | simulation commands; LayerStack changes |
| An immutable read | `...Snapshot` | publish by swapping a pointer | cooked cells, definitions (slice 12) |

- Nothing in these types blocks: a full queue refuses the push, and the producer decides what a drop means.
- Every large flow has its own queue between two fixed threads; the MainThreadQueue is for occasional work.
- The moments work is applied at are the EndOfFrame (Application, the main thread), the TickBoundary (Simulation,
  the thread that drives it) and the SyncPoint (inside a tick, between phases).
- Each primitive has a test with real threads that the `tsan` preset runs under ThreadSanitizer.

## Data ownership

Core keeps three pieces of process-wide state the host sets: the log sink with its user pointer, the minimum log level,
and the assert handler; CryptoCore's, which the entry point sets up (Mbed TLS's PSA state, its random generator
and the threading functions Core gives it, from `CryptoCore::Initialize` to `Finalize`); and one nobody sets: the RID
pools' id counter (`RidAllocBase`, Godot's `base_id`), an atomic
that only counts up, so validators differ across every pool of the process (REN-6, provisional: a counter object handed
to each pool is the alternative). Everything else is a value owned by whoever holds it. A `RidOwner` owns its chunks
and the values in them; a pointer from `GetOrNull` stays valid until that id is freed, and a pool destroyed with live
values logs the leak and destroys them. A `RenderFrameExchange` owns its three frames;
the writer owns the frame `WriteFrame` returned until it publishes it, and the reader the frame `ReadNewest` returned
until its next call. A `WorkerPool` owns its threads and its queue; a job's `user` data and its `JobGroup` belong to
whoever submitted it, and stay alive until the group has been waited for. A registry owns its slots and a copy of
every name and help text; the program owns the registries and hands them to what records into them (they are objects,
not globals). A `ProcessConfig` owns its settings' keys, help texts and values; the program owns it and passes it,
or the values read from it, to what it builds. An arena owns its blocks; what it hands out is valid until its next `Reset`, and no destructor runs.

## Integration points

- Hosts install `SetLogSink` (APP-1's entry point writes to stdout and stderr), `SetMinimumLogLevel` and
  `SetAssertHandler`.
- Lines from another system (a library's own log) enter through `WriteLog`.
- The client writes frames and GodotBridge reads them through one `RenderFrameExchange` the program owns (in slice 2
  the RunicClient program writes and GDB-2 reads); GodotBridge uploads `DebugGeometry`'s arrays as they are.
- A simulation builds one `WorkerPool` (SIM-1) and runs its phases on it; Physics adapts Jolt's job system onto the
  same pool (PHYS-4), so no library owns threads.
- Modules register their metrics and debug streams in the registries the program gives them. The Platform's exporter
  walks `MetricsRegistry::Count` and `Read` (PBND-3); the AttachChannel enables streams and reads them with a
  cursor per reader (NET-7).
- A program builds one `ProcessConfig`, lets each module it composes declare its settings, calls `LoadForProcess`
  with its command line and stops with the error if it fails (RunicServer, SIM-1). The Platform's server bindings and
  the Game's programs declare theirs the same way.
- Every other module uses the types directly.

## Where the code lives

- Templates and `constexpr` functions are defined in their public headers: `Id`, `TickId`, `AuthorityEpoch`,
  `Result`, the world-space operators, `TickRate::Hz`, and the members of `FixedRingBuffer` and `FixedVector`, which the
  implementation writes below each class.
- Everything else is defined in `Source/<Subsystem>/`: `Errors/` (`FailAssert`, `SetAssertHandler`), `Logging/` (the
  sink, the level, `LogLevelName`, `WriteLog`, `Detail::WriteFormattedLog`), `Time/` (`MonotonicNow`, `ToSeconds`,
  `FromSeconds`, `TickRate::TimeOfTick`, `TickRate::TicksIn`), `Math/` (`ToLocal`) and `RenderData/` (`DebugGeometry`'s
  construction and adds, `DebugDraw`'s shapes, `RenderFrameExchange`, from slice 5 `ShapeInstances.cpp` and from slice 8 `DebugMeshes.cpp`). `Ids/` and `Memory/` have no folder yet: those
  subsystems are header-only so far. In RenderData, `Color`, `Camera`, `RenderFrame` and the line-count functions are
  header-only.
- Code derived from Godot (REN-6, Phase B): `Public/Rid.hpp` (core/templates/rid.h), `Public/RidOwner.hpp`
  (core/templates/rid_owner.h), `Public/PagedAllocator.hpp` (core/templates/paged_allocator.h), `Public/SpinLock.hpp`
  (core/os/spin_lock.h) and `Public/HashFunctions.hpp` (core/templates/hashfuncs.h, the functions the device calls),
  header-only, with Godot's MIT header and their origin line; `Tests/RidTests.cpp` ports
  tests/core/templates/test_rid.cpp (its thread-safety case included) and adds the cases the device relies on.
  `Tests/PagedAllocatorTests.cpp` checks the allocator (its thread-safe use from several threads), the spin lock and the
  hash values against Godot's. The pools' reports go through the log as `RUNIC: rid: …`, with Godot's wording.
- Godot's CryptoCore (REN-6, Phase B, checkpoint 1, step 4; decision D79): `Public/CryptoCore.hpp` and
  `Source/Crypto/` (`CryptoCore.cpp` from core/crypto/crypto_core.cpp and the hash texts of core/string/ustring.cpp;
  `Entropy.cpp` from the get_entropy of Godot's linuxbsd, windows and macos platforms; `MbedtlsPlatform.cpp` from
  thirdparty/mbedtls/godot/godot_mbedtls_platform.cpp; `RunicPsaConfig.h`, `RunicMbedtlsConfig.h` and `threading_alt.h`
  from Godot's configuration headers). Godot's BinaryMutex and ConditionVariable are std::mutex and
  std::condition_variable; Godot's `/dev/urandom` fallback, compiled only where getentropy is missing, keeps Godot's
  loop (it reads into the start of the buffer each time and never closes its descriptor: P33). The hash texts zero
  their array first, where Godot leaves it uninitialized for a hash that fails (none does: TF-PSA-Crypto hashes before
  initialization). `Tests/CryptoCoreTests.cpp` ports Godot's hashing, AES and string-hash tests onto CryptoCore and adds
  FIPS 180, RFC 4648 and NIST SP 800-38A vectors and the random sources. Its reports go through the log as
  `RUNIC: crypto: …`, with Godot's wording.
- Godot's Image (IMP-1 and IMP-3 in the Importer; moved here by REN-6, checkpoint 1, step 5, part 2; decision D91):
  `Public/Image.hpp` and `Source/Image/` (`Image.cpp` and `ImageResize.cpp` from core/io/image.cpp, `ImageDetail.hpp`
  for what they share). The texture storage, the scene renderer and the effects read images at run time, and Godot's
  Image is core; the Importer may not reach the Renderer nor the Renderer the Importer. Part 2 added the functions the
  texture storage calls: `Decompress`, `Fill` (with Godot's `_repeat_pixel_over_subsequent_memory`),
  `ConvertRaRgba8ToRg`, `Validate3dImage` and its text, and Godot's static mipmap offsets (`_get_dst_image_size`'s
  levels, down to 1x1). Godot's codec hooks (`_image_compress_*_func`, `_image_decompress_*`), static pointers its
  modules set at startup, are `ImageCodecs`, a table each caller passes (D93): `Compress` and `Decompress` fail with
  the reason when the table lacks the codec, as Godot's `ERR_UNAVAILABLE`. Godot's GPU compression path (betsy,
  `compress_with_gpu`) is not taken: the CPU compressors stand for it, as in IMP-1. `Tests/ImageTests.cpp` (moved from
  the Importer) checks the format table, levels, conversions, mipmaps, resizing and the import fixes, and the
  functions of part 2 (a compressed image is made from its blocks); the Importer tests compression, the Renderer
  decompression. Reports go through the log as `RUNIC: image: …`, with Godot's wording.
  Part 3 (the texture storage) added `Rotate90` (Godot's `rotate_90`, for the 3D placeholder texture, with
  `ClockDirection` from math_defs.h) and moved Godot's half floats here (`Public/HalfFloat.hpp`, D98): MATH-2 left
  `math_funcs.h`'s half floats to the module that needs them, and Image and the texture storage both do. They replace
  Core's own conversions, which rounded to the nearest half where Godot's `make_half_float` truncates and flushes what a
  half cannot hold normalized to +0: an image converted to a half format now holds Godot's values.
  `Tests/HalfFloatTests.cpp` checks Godot's values (and that every normal half survives the round trip), `ImageTests.cpp`
  the quarter turns.
- The engine's version and commit (REN-6, checkpoint 1, step 4; decision D81): `Public/EngineVersion.hpp`, Runic's own
  (Godot's `core/version.h` gives its code the same two values); the build writes the definitions at every build with
  the commit git reports, as Godot's `version_hash.gen.cpp`. `Tests/EngineVersionTests.cpp` checks their form.
- CORE-2's code: `Source/WorkerPool/` (the pool), `Source/Memory/` (`TickArena`), `Source/Metrics/` and
  `Source/DebugStreams/` (the registries). `PerWorker` and the template part of `ParallelFor` are header-only.
- DEV-4's code: `Source/CpuTimeline/CpuTimeline.cpp` (the timeline and the zone) and `TracyBridge.hpp/.cpp` (the one
  file that includes Tracy, compiled with `RUNIC_CPU_TIMELINE_TRACY` in development builds; elsewhere its functions do
  nothing).
- CORE-8's code: `Source/Config/ProcessConfig.cpp` (the sources and the checks) and `Source/Config/SettingsJson.cpp`
  (the one file that includes yyjson: a settings file into its members). `Load` is pure (it reads only its inputs),
  which is what the tests use; `LoadForProcess` reads `<folder>/<module>.json` for every module that declared a
  setting and calls it.
- Formats the tests rely on: a problem is `<source>: <message>`, where the source is `<file> (<path>)` (the member's
  path in the file, `listen.port`), `<file>:<line>:<column>` for JSON that does not parse, `<file>` for the whole file,
  or `command line <argument>`; `Load`'s error is `<n> configuration problem(s)` followed by one indented problem per
  line. In a file a Bool is JSON's `true` or `false`, an Int a JSON number without a fraction, a Text a JSON string; a
  value of another JSON type is reported as `a string`, `a number`, `a number with a fraction`, `an object`, `an
  array`, `null`, `a boolean`. On the command line a Bool is `true` or `false`, an Int decimal with an optional
  sign, a Text everything after the first `=`. A key set twice in one file is a problem; on the command line the last
  one wins.
- The pool: one fixed ring of jobs under one mutex and one condition variable, signalled when a job is queued, when a
  group finishes and when the pool stops. `ParallelFor` submits one runner per worker (at most one per chunk); the
  runners claim chunk numbers from one atomic counter, so the chunks depend on the count and the chunk size only.
- A timing's histogram has `kTimingBuckets` (20) buckets whose limits double from `kFirstTimingBucket` (16 µs) to about
  8.4 s; `Percentile` returns the limit of the bucket that holds the rank asked for, never above the maximum.
- A debug stream stores each record as a 32-bit size and its bytes in a ring; a full ring drops its oldest records,
  and a reader whose cursor is older learns how many it missed.
- Shape instances: the writer keeps the shapes of the list it ended last, in world terms, and compares each `Add`
  with the shape at the same index: another ID there (or a different count at `End`) is a new layout, otherwise a
  difference is a change at that index. A list's revision goes up by one when anything changed and stays when nothing
  did. Both arrays and the list's storage are reserved when they are made, so writing allocates nothing.
- The frame exchange: three slots; the writer's and the reader's are their own, and one atomic byte holds the third
  slot's index and whether it holds a frame the reader has not taken.
- Formats the tests rely on: the default sink writes `<Level>: <message>` and a newline to stderr; `FailAssert` logs
  `assert failed: <condition>[ - <message>] (<file>:<line>)` at Fatal.
- `TickRate`: `TimeOfTick(k)` = ⌈k × 10⁹ / rate⌉ ns and `TicksIn(t)` = ⌊t × rate / 10⁹⌋, computed without overflow by
  splitting k = q × rate + r and t = s × 10⁹ + n. `FromSeconds` rounds half away from zero.

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| CORE-1 | Plain ID types, Result, asserts, logging hooks, time types, the world-space types (on Runic::Math), fixed-capacity containers | Unit tests cover IDs, Result, time conversions and world-space arithmetic; adding two WorldPositions or converting one to a float vector does not compile; fixed-capacity containers never allocate after construction | **Implemented** (v4's slice 1; Phase A's slice 1 adds `Task`, `SpscQueue`, `MpscQueue` and the concurrency note, with 10 tests, clean under ThreadSanitizer) |
| CORE-2 | Worker pool, metrics registry, debug-stream registry, per-tick arenas and per-worker buffers | Jobs run on the pool; metrics are recorded per tick domain; a per-tick arena resets without returning memory to the system | **Implemented** (slice 3, preview branch): `RunicCoreTests` passes with the 40 CORE-2 tests below, with GCC, with clang and warnings as errors, and under ThreadSanitizer, AddressSanitizer and UBSan. Reviewed in Phase A's slice 6 against RunicDocs v5 and kept as built: `WorkerPool.*` (jobs run on the pool), `MetricsRegistry.KeepsOneMetricPerClockDomain`, `TickArena.ResetKeepsItsMemory…` meet the Done when |
| CORE-3 | RenderData foundation: the double-buffered RenderFrame, DebugGeometry and the debug-draw API | A frame is written on one thread and read on another with no lock; debug vertices need no conversion before upload; every debug shape becomes lines and triangles | **Implemented** (slice 2): `RunicCoreTests` passes with the 23 CORE-3 tests below; decisions D1–D3, D5 and D6 in RunicEngine#145; reviewed and kept in Phase A (slice 5), where REN-4 draws it |
| (DEV-4, slice 6) | The CPU timeline: zones through Runic macros on every thread, Tracy for detailed captures, development builds only | A frame's zones per thread show in the trace window; a shipping build compiles the macros to nothing | **Implemented** (Phase A, slice 6): `RunicCoreTests` passes with the 10 tests below; the trace window is DevOverlay's |
| (REN-6 addition, Phase B) | Godot's RID and RID_Owner (core/templates), which the render device's port needs and later ports (text, audio) share | Godot's RID tests pass, the thread-safety case under ThreadSanitizer | **Implemented** (Phase B, slice 14b, REN-6 checkpoint 1 step 3): `Rid.*`, `TypedRid.*`, `RidOwner.*`, `RidPtrOwner.*`. Core is Godot's core/templates' home: RunicDocs › Godot-derived code makes RID_Owner a chunked handle pool with generations and typed handles; the port map gains rows for rid.h and rid_owner.h |
| (REN-6 addition, Phase B) | Godot's Image (core/io/image), from the Importer: the texture storage, the scene renderer and the effects read images at run time | Godot's Image tests pass in Core; a compressed image decompresses through the Renderer's codecs | **Implemented** (Phase B, slice 14b, REN-6 checkpoint 1 step 5, parts 2 and 3; D91, D93, D98): `Image.*` (20 tests), `HalfFloat.*` (2) |
| CORE-4 to CORE-7 | RenderData kinds: scene, world state, water and fields, effects | See RunicDocs › Modules, work packages | Not started (slices 22, 25a, 42a, 44+) |
| (slice 5 addition) | `RenderInstanceId` and shape instances: debug shapes the presenter keeps between frames | Unchanged shapes keep their revision whatever the origin does; a reader that skipped a frame can tell | **Implemented** (slice 5, preview branch): `RunicCoreTests` passes with the 12 tests below (10 where asserts are compiled out). Not in the plan: GDB-3 (slice 5) presents instances by `RenderInstanceId`, which the plan defines with CORE-4 in slice 22; they stay (RunicDocs › Decisions log › Render instances in Core, the owner, 10 December 2026). Phase A's slice 8 (REN-5) puts each shape in a render cell (`RenderCell.hpp`): `Begin` takes no origin, nothing is dropped for its distance, and `RenderCell.*` and `ShapeInstances.*` test it |
| (slice 8 addition) | Cached debug meshes and the physics layer's geometry | A large shape's geometry crosses to the reader once and each frame carries only its instances; the physics geometry travels apart from the debug shapes | **Implemented** (slice 8, preview branch): `RunicCoreTests` passes with the 4 tests below. CORE-3 lists cached debug meshes; slice 2 left them for their first user, GDB-4 (slice 8). `RenderFrame::physics` is not in the plan's RenderFrame (which has one `debug`): the physics layer toggles apart from the debug shapes; awaiting the owner |
| CORE-8 | Process configuration: typed settings read once at start from defaults, the module's JSON settings file (checked against its schema) and the command line (--key=value), in that order of precedence; no environment variables | A setting resolves from each source in precedence order; an unknown key or a bad value is reported with its source; an environment variable changes nothing | **Implemented** (Phase A, slice 6; the preview's slice 3 version, built before RunicDocs v5 decided the formats, is reworked): `RunicCoreTests` passes with the 20 CORE-8 tests below; the JSON reader is yyjson 0.12.0 (RunicDocs names no library: an open item for the owner) |

CORE-1's acceptance tests (`RunicCoreTests`): `PlainIds.*`, `Result.*`, `Assert.*`, `Log.*`, `LogDefaultSink.*`,
`Time.*`, `WorldSpace.*`, `FixedContainers.*`, and Phase A's `Task.*`, `SpscQueue.*` and `MpscQueue.*` (order across
threads, nothing lost, no allocation after construction; clean under ThreadSanitizer), plus the `*DeathTest.*` suites that run where asserts are on; the
type-rule checks are `static_assert`s in the test sources, so a violation stops the build.

CORE-3's acceptance tests: `RenderFrameExchange.*` (a frame written on one thread is read whole on another; one
lock-free atomic; no allocation), `DebugGeometry.*` and `Color.*` (the vertex layout Godot uploads; the budget; text
copied in), `DebugDraw.*` (every shape's lines against its line-count function; filled triangles keep their opacity;
the batch; degenerate shapes; no allocation for a frame of every shape) and `Camera.*`.

The slice 5 addition's tests: `ShapeInstances.*` (an empty list at revision 0; the first list is a new layout with
positions relative to its origin; unchanged shapes keep the revision when the origin moves; a moved, recolored,
resized, re-kinded or turned shape is listed by its index; adding, removing or reordering changes the layout; the
capacity and the reach of a 32-bit position; a reader that skipped a frame through the exchange sees a base it did not
apply; no allocation once made; a frame holds shapes beside its debug geometry) and `ShapeInstancesDeathTest.*`.

The slice 8 addition's tests: `DebugMeshLibrary.*` (meshes by ID with a revision per change; a replaced mesh still
held by a reader stays whole; shared by a writer and a reader thread, revisions only moving forward),
`DebugGeometry.ListsMeshInstancesUpToItsCapacity` (no allocation; dropped and counted past the capacity; cleared) and
`RenderFrame.CarriesThePhysicsLayersGeometryApartAndTheExchangeItsMeshes`.

CORE-2's acceptance tests: `WorkerPool.*` (every job runs once; jobs run on the pool's threads at the same time and
never share a slot; the barrier; nested submits and waits; a full queue; `ParallelFor` covers every index once with
chunks that do not depend on the worker count; no allocation), `PerWorker.*`, `TickArena.*` (aligned, non-overlapping
storage; a reset tick allocates nothing and returns nothing; an oversized request), `MetricsRegistry.*` (one metric per
clock domain; percentiles; several threads; no allocation; a full registry) and `DebugStreamRegistry.*` (a disabled
stream keeps nothing; two readers; a full ring; several publishing threads; no allocation).

DEV-4's tests here: `CpuTimeline.*` (a frame's zones per thread with their depth; a frame holds what ended since the
last one; a thread outside a scope records nothing; a thread that left shows once; zones past the capacity are counted
and recording never allocates; threads record while frames end; a pool's workers show with their jobs; Tracy does not
run until started), `CpuTimelineShipping.*` (the macro as a shipping build compiles it: nothing, not even its
argument) and `CpuTimelineDeathTest.*` (a thread joins one timeline at a time).

CORE-8's acceptance tests: `ProcessConfig.*` (defaults; each source wins over the ones before it; every kind from
every source; a nested object is a deeper key; an unknown key and a bad value or JSON type reported with their source,
all at once; JSON that does not parse, a file that is not an object, a key twice, malformed flags; `Describe` and
`Modules`), `ProcessConfigFolder.*` (the running process: each module's file in the `--settings` folder, a problem
names the file, an environment variable changes nothing, a missing folder, an unreadable file, no flag) and
`ProcessConfigDeathTest.*` (declaring twice, after the load, a bad key, a key without its module, a default outside
its range).

## Future extensions

- More setting kinds (a decimal number, a duration, a list), each with the package that first needs it.
- Reloading a development flag while the process runs, if a tool needs it; today the configuration is read once.
- A listing of every setting with its help (`--help`), built on `Count` and `Describe`.
- Changing a pool's worker count at a TickBoundary (RunicDocs › Threading model), when a process resizes
  its CPU allotment; today the count is fixed when the pool is built.
- A lock-free or work-stealing queue, if the queue's mutex shows in a profile (slice 38, battle scale).
- Worker-busy time per slot, for the worker-utilization metric, next to the job counts the pool keeps today.

- A container whose capacity is chosen at construction and allocated once, when its first consumer needs one
  (Network, slice 12).
- An error code in `Error`, when a caller must branch on the kind of failure.
- Copying and moving the fixed containers, when a consumer needs it.
- More plain ID kinds, added to `PlainIds.hpp` by the package that first needs each.
- Several writers into one frame (per-worker debug geometries merged in a fixed order), when extraction runs on the
  worker pool (CLI-1 and later).

None of these belongs in CORE-1 or CORE-3.
