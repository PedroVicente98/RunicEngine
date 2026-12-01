# Runic::Streaming

Simulation core · Headless: yes · Packages: STREAM-1, STREAM-2 · Status: empty until STREAM-1 (slice 11c) starts the
module

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): Cell streaming: puts cooked cells into a simulation and takes them out at safe ticks through content handlers that modules register (static collision and volumes here; nav tiles, water fragments and spawn areas from their own modules; visual lists and collision for prediction on the client), with load requests from World’s activation volumes or a whole cooked folder for tests and the editor, asynchronous reads through Assets and a per-tick budget

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Core, Assets, World, Physics, Simulation

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | The module's API: the only headers other modules may include, by their path under `Public/` (flat unless noted below). No library types. | every package that adds API |
| [`Source/Requests/`](Source/Requests/README.md) | What to load and unload: a whole cooked folder (tests, the editor, the programs), later the load and unload requests of World's activation volumes. | STREAM-1 (slice 11c), STREAM-2 (slice 21) |
| [`Source/ContentHandlers/`](Source/ContentHandlers/README.md) | The registry of content handlers, one per kind of cooked data, and the handlers this module owns: static collision as Physics bodies, volumes into World. | STREAM-1 (slice 11c) |
| [`Source/Apply/`](Source/Apply/README.md) | Cells read on I/O threads applied to the simulation at safe ticks, and taken out again, within a per-tick budget. | STREAM-1 (slice 11c), STREAM-2 (slice 21) |
| `Tests/` | GoogleTest tests, registered with CTest; one test executable per module. | every package |
| `ARCHITECTURE.md` | The module contract: purpose, public API, ownership, allowed and forbidden dependencies, threading, work packages and their status. | the first package's contract session |
| `CMakeLists.txt` | One `runic_add_module(...)` call. | the first package |


## How the folders fill

Nothing here is code yet. STREAM-1 (slice 11c) starts the module: its contract session writes `ARCHITECTURE.md`, `CMakeLists.txt`, the public headers and the failing acceptance tests; its implementation session fills the `Source/` folders the package needs, and RunicServer, the editor's local world and the Cooker's test move onto it. A folder whose package has not started holds only its README. The `Source/` folders are named for what each package builds; the contract session may rename them before code exists.

## Sources

The catalog row and package slices were read from RunicDocs › Architecture (as of 2026-12-01, commit 4ae11cd). When RunicDocs and this file disagree, RunicDocs wins.

- RunicDocs › Architecture › World space coordinates, cells and activation (Engine) › Runtime loading and ownership
- RunicDocs › Architecture › Modules, work packages and the implementation contract › STREAM-1, STREAM-2
- RunicDocs › Development › Slice 11c · Cells in the simulation
