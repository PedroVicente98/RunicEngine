# phase-b/ — Phase B on one branch

The state of the Phase B run (slices 14a to 23): the whole Godot 4.8 port, one to one, then Runic's own work on top of
it. How the run works, its prompt, what may be decided alone and when to stop: RunicDocs › Architecture › Continuous
development (Engine). This file only holds where the run is.

The branch `phase/b` was cut on 26 December 2026 from `stage-a-part-2` (225572a), which holds the finished Phase A and
is not in `main` yet. RunicDocs' changes go to its own branch `phase/b`.

## Start here

1. `phase-b/setup.sh` (Godot's source and binary, the tools).
2. The first line below that is not Done is the next work. **Next step** says exactly where a stopped session was.
3. RunicDocs › Godot port map lists the Godot files of each line; the Godot parity table, the techniques.

**Next step:** REN-14. The eight shaders of its Origin table merge cleanly by three-way merge (Godot 4.7.2 as the
base, Runic's file, Godot 4.8); then the C++ side of their data (scene data, instance data, lightmaps, the DFG
format, the new bindings 37 and 38), hunk by hunk, then the references rendered again by Godot 4.8.

The first session (28 December 2026) is done: RunicDocs' `phase/b` was cut from `docs/godot-4.8-port` with the owner's
unpushed commits brought in (below), `checks.catalog_sync` passes, and the `debug` tests pass, 753 of 753, with the GPU and
the validation layer required (`programs.runic_editor_viewports` aside: see Open items).

## State

Status is Not started, In progress (with the step), Done, or Blocked (with the reason and the branch that holds the
work). Commits are the contract's and the code's.

| Slice | Package or checkpoint | Status | Commits |
| --- | --- | --- | --- |
| 14a · New Godot base | MATH-2 | Done | e0ba5f0 |
|  | REN-14 | In progress: reading the 4.8 diff (the shaders merge clean; the C++ side next) | |
|  | IMP-3 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 14b · The Godot port | IMP-4 | Not started | |
|  | REN-6 checkpoint 1 · Device, shaders and storage | Not started | |
|  | REN-6 checkpoint 2 · Scene culling | Not started | |
|  | REN-6 checkpoint 3 · Clusters, lights and shadows | Not started | |
|  | REN-6 checkpoint 4 · Sky, fog and GI | Not started | |
|  | REN-6 checkpoint 5 · Effects, antialiasing and upscaling | Not started | |
|  | REN-6 checkpoint 6 · Decals, particles, skeletons, trails, streaming | Not started | |
|  | REN-6 checkpoint 7 · Ubershaders and pipeline compiles | Not started | |
|  | TXT-1 | Not started | |
|  | REN-7 | Not started | |
|  | AUD-3 server and streams | Not started | |
|  | AUD-3 effects | Not started | |
|  | AUD-3 drivers | Not started | |
|  | ANIM-1 tracks and mixer | Not started | |
|  | ANIM-1 graph | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 15 · Scenarios | CLI-10 | Not started | |
|  | DEV-2 | Not started | |
|  | BUILD-3 | Not started | |
|  | APP-2 | Not started | |
|  | EDT-24 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 16 · Live inspection and editing | CORE-9 | Not started | |
|  | ECS-3 | Not started | |
|  | SIM-9 | Not started | |
|  | SIM-10 | Not started | |
|  | SIM-13 | Not started | |
|  | EDT-18 | Not started | |
|  | DEV-3 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 17 · Editor essentials | EDT-22 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 18 · Material editor | EDT-25 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 19 · UI layer | UI-1 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 20 · World UI | CORE-4 (its world anchors only, brought forward from slice 47) | Not started | |
|  | CLI-6 | Not started | |
|  | UI-2 | Not started | |
|  | UI-4 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 21 · Sound and music | AUD-1 | Not started | |
|  | AUD-2 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 22 · Meshes and terrain | REN-8 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 23 · Animated characters | IMP-2 | Not started | |
|  | COOK-5 | Not started | |
|  | **Stop: ask the owner how the graph binds to the ECS** | — | |
|  | ANIM-2 | Not started | |
|  | CLI-5 | Not started | |
|  | REN-9 | Not started | |
|  | EDT-23 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |

## Open items for the owner

Decisions the run takes alone are **provisional**: each says the alternative and what changing it later costs.

- **Godot parts no plan names:** skeleton modifiers and IK, the interactive music streams, the randomizer and generator
  streams, Theora video. Left out until the owner answers (RunicDocs › Godot parity table › Next to the ported modules).
- **One BVH pair per 64 m cell** could mean tens of thousands of trees at long draw distances. REN-6 checkpoint 2
  measures it against blocks of cells and keeps the faster one.
- **CORE-4 in slice 20:** CLI-6 needs its world anchors, and the plan has CORE-4 in slice 47. The run brings that part
  forward.
- **What came into `phase/b` on 28 December 2026 (provisional).** RunicDocs: the owner's unpushed local commits of 10 to
  18 December (the Engine and Game module tables, the Phase A order with CNT-1 in slice 9, EDT-3's Runic::Inspector, open
  core and the editor's look and usability rules); where they met the 26 December plan, its wording won (SDL3, ANIM-2).
  RunicEngine: the owner's requests of 18 December that were committed but not pushed: DEV-4's readable trace, `preview/`
  removed, SIM-1's pause and single steps, EDT-1's Inter and JetBrains Mono fonts with the tool strip and layout reset,
  and the RunicEditor's Play, Pause and Step. **Left out:** the re-plan of 18 December (RunicDocs `9ab1be6` on the
  owner's local `main`: Engine essentials first, with transport, replication and play from the editor in slices 18 to
  20) and the slice-number fixes that followed it (RunicEngine `2c89d99`, RunicGame `8d7556e`, RunicPlatform `49086cc`),
  because the 26 December plan replaces that order and this run follows it. If the owner still wants the server and
  clients in Phase B, the plan changes in RunicDocs first; the left-out commits stay on the local branches.
- **`programs.runic_editor_viewports` needs an unlocked desktop.** On 28 December the session was locked, so the
  compositor presented no frames to the editor's X11 window and the test timed out; it passed in Phase A. While
  presentation blocks, the editor also ignores SIGTERM (only SIGKILL stops it): to be looked at with the render thread.
- **The references' tools:** `setup.sh` reports Xvfb and lavapipe missing system-wide; the run uses the private copies
  Phase A unpacked and checked (`~/.cache/runic-xvfb`, `~/.cache/runic-lavapipe`), no sudo needed.
- **MATH-2 landed as one commit** (contract and code together; provisional): the package is small and its contract
  does not build without its code.
- Phase A's own open items stay in [phase-a/README.md](../phase-a/README.md).

## Measurements

| What | Before | After | Godot 4.8 | Machine |
| --- | --- | --- | --- | --- |
| First lit scene: Godot 4.8's image against the 4.7.2 reference | — | 100% of the pixels within 8/255 (largest difference 4), 79.5% identical | — | lavapipe, 26 December 2026 |
| Culling, 10,000 and 50,000 instances | | | | |

## Hours

| Slice | Hours |
| --- | --- |
