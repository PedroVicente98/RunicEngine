# preview/ — slices 3 to 11 on one branch

This folder exists only on the branch `preview/slices-3-11`. The branch was cut from `slice/2` to build slices 3 to 11
in one place, so the owner can see where the project is heading without mixing that work into the slice branches,
`main`, the GitHub issues or RunicDocs. Nothing here is merged anywhere, and no issue or RunicDocs note was changed.

Each slice was built in the order of the roadmap, package by package, the way the slice pipeline asks (RunicDocs ›
Building with Claude Code): the contract first (the module's `ARCHITECTURE.md`, its public headers, its acceptance
tests), then the code, then the checks. Every package is one commit named after it (`CORE-2: …`); a RunicGame package (GAME-1) is committed on RunicGame's
branch of the same name, `preview/slices-3-11`. Every slice ends
with a commit that adds its note here. The work stopped only after finished packages: the table below says how far it
got, and every slice in it is done.

## Status

| Slice | Packages | Status | Note |
| --- | --- | --- | --- |
| 3 · Fixed-step clock | CORE-2, CORE-8, SIM-1 | **Done** | [slice-03-fixed-step-clock.md](slice-03-fixed-step-clock.md) |
| 4 · ECS and world coordinates | ECS-1, EVT-1, ECS-2, WORLD-1 | **Done** | [slice-04-ecs-and-world-coordinates.md](slice-04-ecs-and-world-coordinates.md) |
| 5 · Moving entities | SIM-2, CLI-1, GDB-3 (and a Core addition) | **Done** | [slice-05-moving-entities.md](slice-05-moving-entities.md) |
| 6 · Editor shell | GDT-2, GAME-1 (RunicGame, same branch name) | **Done** | [slice-06-editor-shell.md](slice-06-editor-shell.md) |
| 7 · Physics | PHYS-1, PHYS-2, SIM-8, CLI-2 (and fixes to PHYS-1 and GDT-2) | **Done** | [slice-07-physics.md](slice-07-physics.md) |
| 8 · Physics view | PHYS-3, GDB-4, GDT-3 (and a Core addition) | **Done** | [slice-08-physics-view.md](slice-08-physics-view.md) |
| 9 · First cooker proof | CNT-1, ASSET-1, COOK-1, GDT-4 | **Done** | [slice-09-first-cooker-proof.md](slice-09-first-cooker-proof.md) |
| 10 · Worker pool | PHYS-4, SIM-3 | **Done** | [slice-10-worker-pool.md](slice-10-worker-pool.md) |
| 11 · Spatial index | WORLD-2 | **Done** | [slice-11-spatial-index.md](slice-11-spatial-index.md) |

## The whole branch, checked (2026-11-18)

Slices 3 to 11 are done: 26 packages. 25 are Engine packages, on this branch since `slice/2` (`git log
origin/slice/2..` lists them); GAME-1 is on RunicGame's branch. Every package has its own commit or commits, named after it, and
every slice ends with its note's commit.

- **The Engine, both builds.** The debug build (Godot, tools) runs 532 tests and the headless build 420, all passing.
  That includes the build checks (`checks.catalog_sync`, the public-header and include scans, the headless check)
  and every program's CTest.
- **Every headless module under every checker.** Core, Application, Events, ECS, Content, Assets, World, Physics and
  Simulation pass under AddressSanitizer with UBSan, ThreadSanitizer, clang and Release. The Client module's tests
  pass in the presentation trees (ASan, clang, Release).
- **RunicGame** (`preview/slices-3-11`) rebuilds against this Engine: RunicGameClient, RunicGameServer, its editor
  library and RunicEditor build, and its 9 tests pass. (Until slice/1 was merged into it, with GAME-0, its server and
  client build tests failed: they linked the `Runic::Runtime` bundle the Engine removed in slice 1.)
- **RunicPlatform** (`main`, untouched by these slices) builds against this Engine, and its one test passes when run
  directly. CTest cannot list it, because its discovery script is not found. The same happens against `slice/2`, so
  this branch did not cause it; it is the Platform's to look at.
- **Where the plan goes next.** Slice 12 (Transport) is the Platform's GameNetworkingSockets transport, so this branch
  ends here. The notes' decision tables were the review list: about a dozen per slice, each with
  its reason and its alternative.

## After the check (2026-11-19)

The owner ran every launch configuration on build folders made before slice 3, and the Engine did not compile:
about 30 errors in Physics and ECS (`JPH::CharacterContact`, `Vec3::sOne`, `mExtraConvexRadius`,
`EcsDontFragment`). Nothing on the branch was wrong. FetchContent had stored the folders of the earlier pins
(`external/flecs-4.0.4`, `external/JoltPhysics-5.2.0`) in those build folders' caches, and the Engine kept a cached
folder, so the moved pins (Flecs 4.2.0, Jolt 5.6.0) never reached them. Fixed in `cmake/RunicThirdParty.cmake`:
`runic_pinned_source_dir` replaces a cached folder of an earlier pin, says so in the configure output, and keeps a
developer's override outside `external/`; GoogleTest uses it too. The build test `build.pinned_source_dir` covers
the four cases. Old build folders now heal on their next configure.

At the same time, RunicGame's `preview/slices-3-11` moved its RunicEngine submodule from the end of slice 1
(8378904) to this branch, so CI and fresh clones build what a local build next to this checkout builds. Its
RunicPlatform pin stays at b077b5f, the Platform's `slice/1` head: these slices did not change the Platform, and in a
RunicGame build the Engine comes from RunicGame's own pin, not the Platform's.

## Before the merge

Work the owner asked for, to be done on this branch before slices 3 to 11 are merged:

- **Mirrored placements cook correctly** (owner, 2026-12-01): slice 9's D6 refused them. Scope and acceptance tests:
  [slice-09-first-cooker-proof.md › Before the merge](slice-09-first-cooker-proof.md#before-the-merge-mirrored-placements-owner-2026-12-01).

## The owner's review and the merge (2026-12-10)

The owner reviewed slices 1 to 11 on this branch, and they merge into `main` as they are, Godot included, to close
the preview before Phase A (RunicDocs › Vertical-slice roadmap › Phase A starts). The branch left 123 decisions in
these notes: 94 stay as the code does them, 26 change in a named slice of the v5 roadmap, 2 no longer apply and 1 was
the owner's choice. Each note's table, now "Decisions and the owner's verdict", marks the 29 that do not stay.
Slice numbers in the marks are v5's; these notes keep their preview numbers (preview slice 3 is v5 slice 6, and so
on, as the roadmap's "Was" column says). The mirrored-placements fix is the first work on `phase/a`, before slice 0
removes Godot. From here on the work is on `phase/a` and its notes are in `phase-a/`.

## How this differs from the normal pipeline

- **No owner review between steps.** The pipeline has the owner approve each contract before code and each slice's
  walkthrough before the next slice. Here every step ran without those stops, so every design choice the pipeline
  would have asked about is listed under "Decisions and the owner's verdict" in the slice's note. They are choices, not
  facts: any of them may change when the slice is built for real.
- **Slice notes live here**, not in GitHub issues: one file per slice with its brief (what was built, the decisions)
  and its walkthrough (the order to read the code in, one tick or frame traced through it, what each test proves, the
  cost of the hot paths, what is left for later slices).
- **Module documents are the real ones.** Each module's `ARCHITECTURE.md` and `README.md` were written and updated as
  the pipeline requires, with the status "implemented on the preview branch, awaiting the owner's review".

## Building and checking

```sh
cmake --preset headless && cmake --build --preset headless && ctest --preset headless   # no Godot: slices 3, 4, 7, 10, 11
cmake --preset debug && cmake --build --preset debug && ctest --preset debug            # with Godot: slices 5, 6, 8, 9, and 7's and 11's client scenes
```

Every package was also built with clang and warnings as errors, in Release, and run under ThreadSanitizer,
AddressSanitizer and UBSan (GCC), in build folders that are not part of the repository.
