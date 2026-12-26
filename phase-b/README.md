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

**Next step:** first session. Create RunicDocs' `phase/b`, bring in the owner's unpushed commits, make
`checks.catalog_sync` pass (RunicDocs › Continuous development › Starting a session), run the `debug` tests, then
MATH-2.

## State

Status is Not started, In progress (with the step), Done, or Blocked (with the reason and the branch that holds the
work). Commits are the contract's and the code's.

| Slice | Package or checkpoint | Status | Commits |
| --- | --- | --- | --- |
| 14a · New Godot base | MATH-2 | Not started | |
|  | REN-14 | Not started | |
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
- Phase A's own open items stay in [phase-a/README.md](../phase-a/README.md).

## Measurements

| What | Before | After | Godot 4.8 | Machine |
| --- | --- | --- | --- | --- |
| First lit scene: Godot 4.8's image against the 4.7.2 reference | — | 100% of the pixels within 8/255 (largest difference 4), 79.5% identical | — | lavapipe, 26 December 2026 |
| Culling, 10,000 and 50,000 instances | | | | |

## Hours

| Slice | Hours |
| --- | --- |
