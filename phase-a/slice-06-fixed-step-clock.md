# Slice 6 · Fixed-step clock

Packages: SIM-1 ([#13](https://github.com/PedroVicente98/RunicEngine/issues/13)), CORE-2
([#12](https://github.com/PedroVicente98/RunicEngine/issues/12)), CORE-8
([#197](https://github.com/PedroVicente98/RunicEngine/issues/197)), DEV-4
([#276](https://github.com/PedroVicente98/RunicEngine/issues/276)). Slice issue
[#146](https://github.com/PedroVicente98/RunicEngine/issues/146). Done on 17 December 2026, on `phase/a`:

| Package | Commits |
| --- | --- |
| SIM-1, CORE-2 | review `44470bb` (kept as built) |
| CORE-8 | contract `8196a39`, code `82d898a` (reworked to RunicDocs v5) |
| DEV-4 | contract `3b078a6`, code `d6f3ca1` |

## What was built

The slice's kind is "Same": SIM-1 and CORE-2 came from the preview branch (v4's slice 3) and were reviewed, not
rewritten. Two parts were not "the same": RunicDocs v5 changed how settings are written (CORE-8), and the CPU
timeline (DEV-4) is new.

**SIM-1 and CORE-2, reviewed.** The scheduler runs the 60 Hz master clock with its 30, 20 and 10 Hz domains, the
Simulation layer and the domain metrics; the worker pool, the metrics and debug-stream registries, the per-tick arenas
and the per-worker buffers sit under it. Their Done when were already proven by tests
(`SimulationRuntime.DomainTickCountsStayExactOverALongRun`, `SimulationLayer.AnUnevenLoopNeverDriftsOverALongRun`,
`WorkerPool.*`, `MetricsRegistry.KeepsOneMetricPerClockDomain`, `TickArena.*`), so both stay as built.

**CORE-8, reworked.** The preview read a `key = value` file, `RUNIC_CFG_*` environment variables and `--set key=value`.
RunicDocs decided on 8 December 2026: JSON with a schema for every file written by hand, `--key=value` on the command
line, no environment variables. Now:

- Each module's settings are one JSON object in `<module>.json`, in the folder `--settings` names: `simulation.json`
  holds `{"workers": 4}`. A nested object is a deeper key (`{"listen": {"port": 9000}}` in `server.json` is
  `server.listen.port`).
- The settings a program declares are the files' schema: an unknown key, a value of the wrong JSON type (a string where
  a number goes) or outside its range is reported with the file and the member's path, all at once, and the process
  stops. JSON that does not parse is reported with its line and column.
- The command line sets one with `--simulation.workers=4`; it wins over the file.
- Nothing is read from the environment (a test sets three spellings of the variable and checks nothing changes).

The JSON is read by yyjson 0.12.0 (MIT), the one file `Source/Config/SettingsJson.cpp` includes it; no yyjson type
leaves it. RunicServer's flags, its CTests and the Simulation's settings tests moved to the new form.

**DEV-4, the CPU timeline.** A zone is `RUNIC_ZONE("Client.Render");`: from that line to the end of the scope. Any
thread that joined a `CpuTimeline` records its zones into its own buffer; `EndFrame` gathers what every thread ended
since the last call. In a development build:

- RunicClient's main thread joins a timeline and the overlay's new **Trace** window shows the previous frame: a row per
  thread, a line per depth, each zone a bar across the frame, coloured by its name, with its time on hover.
- The application loop marks `Application.Frame` and its parts (update, render, EndOfFrame); the Simulation marks each
  master tick; the worker pool joins its threads ("worker 1", "worker 2"…) and marks each job.
- `--tracy` (RunicClient, RunicServer) starts Tracy 0.15.0, so the Tracy profiler can connect on localhost and capture
  the same zones in detail. Nothing of Tracy runs before that: no thread, no socket, which keeps the tests quiet.

In a shipping build `RUNIC_ZONE` is nothing (not even its argument is evaluated, which a test checks) and Tracy is not
linked (the shipping check would fail configure if an executable reached it).

## How the code is organized

| Where | What |
| --- | --- |
| `Core/Public/ProcessConfig.hpp` | The settings API: declare, load (files and command line), read, describe |
| `Core/Source/Config/ProcessConfig.cpp` | The sources, the schema walk, the problems |
| `Core/Source/Config/SettingsJson.cpp` | A JSON text as plain values (the only yyjson user) |
| `Core/Public/CpuTimeline.hpp` | The timeline, the frame types and the `RUNIC_ZONE` macro |
| `Core/Source/CpuTimeline/CpuTimeline.cpp` | The per-thread buffers, `EndFrame`, the zone |
| `Core/Source/CpuTimeline/TracyBridge.cpp` | The only Tracy user: start, zones, thread names |
| `DevOverlay/Source/Overlay/TraceLayout.cpp` | A frame's zones as bars (no ImGui, tested directly) |
| `DevOverlay/Source/Overlay/DevOverlayLayer.cpp` | `DrawTrace`: the window |
| `cmake/Dependencies.cmake` | The yyjson and Tracy recipes (pinned, SHA-256 checked) |

## How to read it

1. `Core/ARCHITECTURE.md`: the CORE-8 rows (Owns, "Formats the tests rely on") and the CPU timeline (Owns, Threading).
2. `Core/Tests/ProcessConfigTests.cpp`: every rule of the settings, one test each.
3. `ProcessConfig.cpp`: `LoadMembers` (the schema walk), then `LoadCommandLine`, then `LoadForProcess`.
4. `Core/Tests/CpuTimelineTests.cpp`, then `CpuTimeline.cpp` (`EndFrame`, `ZoneScope`).
5. `DevOverlay/ARCHITECTURE.md` ("The trace window"), then `DrawTrace` in `DevOverlayLayer.cpp`.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug    # 626 tests
./build/debug/bin/RunicClient                         # F1 overlay: the Runic page and the Trace window
./build/debug/bin/RunicClient --tracy                 # then open the Tracy profiler (0.15.0) and connect to localhost
./build/debug/bin/RunicServer --quit-after 120 --clock-demo --simulation.workers=2
mkdir -p /tmp/settings && echo '{"workers": 3}' > /tmp/settings/simulation.json
./build/debug/bin/RunicServer --quit-after 60 --settings /tmp/settings              # "simulation.workers = 3 (file)"
./build/debug/bin/RunicServer --quit-after 60 --simulation.wokers=2                 # a typo: reported, exit code 1
```

## Decisions taken in the slice

1. **The JSON library is yyjson 0.12.0.** RunicDocs decides JSON with a schema but names no library. yyjson is one C
   file, MIT, reports the line and column of an error and throws no exceptions. It is private to Core; RunicDocs'
   list of libraries needs it added (an open item below).
2. **The declared settings are the schema**, so a module writes its settings once (in code, with defaults, ranges and
   help) and the file is checked against them; no separate schema file to keep in step.
3. **A key names its module first** (`simulation.workers`): the first word picks the file. Declaring a one-word key
   is now a programming error.
4. **The CPU timeline lives in Core, the window in DevOverlay.** RunicDocs puts DEV-4 in DevOverlay, but zones must be
   recorded on every thread of every process, the headless server included, and DevOverlay is a development-only
   presentation module no server links. So the recording, the macro and Tracy are Core's (recorded as DEV-4's
   interface change in Core's contract) and DevOverlay only draws.
5. **Tracy starts only when asked** (`--tracy`), on localhost, and sends zones only while the profiler is connected.
   Sampling, context switches, system tracing and its crash handler are off: they need privileges or take over
   signals.
6. **The Trace window stands in for the Metrics dock** of RunicDocs (Tools), which comes with the editor (EDT-2): the
   same view moves there.
7. **A thread-local pointer** says which timeline buffer is the calling thread's: the one piece of per-thread state
   the macro needs, since a zone names no timeline. Everything else is owned by the timeline the program creates.

## Verification

- Every preset passes; the counts are in the table below. ci-clang caught a recursive type in the JSON values on its
  first run (fixed before the CORE-8 commit was final).
- A timeline test failed once in 626 under ctest: `EndFrame` read a thread's zones and whether it had left under two
  different locks, so a thread that recorded and left in between lost its last zones. Both are now read under one
  lock; the timeline tests then passed 300 repetitions in a row.
- The DevOverlay tests (9) with validation, on Intel (Mesa).

| Preset | Tests |
| --- | --- |
| debug | 626 |
| ci-gcc, ci-clang (warnings as errors) | 627 each (they also built slice 7's first CTest) |
| headless | 480 |
| asan | 432 |
| tsan | 433 |
| shipping | 565 (release; no DevOverlay, no Tracy; `CpuTimelineShipping` and the Tracy test run here too) |

## Open items for the owner

- **yyjson** as the JSON library (pinned, MIT): RunicDocs names none; adding it to RunicDocs' libraries needs your yes.
- **Tracy 0.15.0** (BSD-3-Clause, development builds only) is pinned the same way; RunicDocs names Tracy but not its
  version.
- **The CPU timeline's placement** in Core (decision 4) differs from RunicDocs' DEV-4 row (DevOverlay): keep it, or
  move the recording somewhere else?
- The trace window and `--tracy` by eye, with the test guide.

## Hours

About 4 hours on 17 December 2026 (an estimate):

| Work | Time |
| --- | --- |
| RunicDocs v5 read for slice 6; SIM-1 and CORE-2 reviewed | 0.5 h |
| CORE-8 rework: contract, yyjson, the schema walk, RunicServer and Simulation | 1.5 h |
| DEV-4: the timeline, Tracy, the window, the programs, the race | 1.5 h |
| Presets, docs and this note | 0.5 h |
