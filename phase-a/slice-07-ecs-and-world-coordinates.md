# Slice 7 · ECS and world coordinates

Packages: ECS-1 ([#14](https://github.com/PedroVicente98/RunicEngine/issues/14)), ECS-2
([#195](https://github.com/PedroVicente98/RunicEngine/issues/195)), WORLD-1
([#16](https://github.com/PedroVicente98/RunicEngine/issues/16)), EVT-1
([#15](https://github.com/PedroVicente98/RunicEngine/issues/15)). Slice issue
[#147](https://github.com/PedroVicente98/RunicEngine/issues/147). Done on 17 December 2026, on `phase/a`:

| Package | Commits |
| --- | --- |
| ECS-1, ECS-2, WORLD-1, EVT-1 | review and RunicServer's `--ecs-demo`: `54379cb` |

## What was built

The slice's kind is "Same": the four packages came from the preview branch (v4's slice 4) and were reviewed against
RunicDocs v5, which describes them as the preview built them:

- **ECS-1**: the Flecs 4.2 world behind Runic types (entities, components, queries, deferred changes); Flecs types only
  in the opt-in `Runic::ECSNative` target, and configure lists every module that links it.
- **ECS-2**: one declaration per state, whose category picks its storage: a hot flag is a Flecs toggle, a relation
  with many targets is kept apart (DontFragment), a content flag is a bit and a value a field in a compact per-entity
  container, a derived state is a condition computed when asked. Hot and content flags never move an entity to
  another table; observable states report entering and leaving as facts. The benchmark's numbers are in ECS's
  ARCHITECTURE.md.
- **WORLD-1** (module Runic::Spatial, the former Runic::World): region-local origins over Core's 64-bit world
  positions, the world registry, Region, Sector and sparse 3D Cell keys.
- **EVT-1**: typed event buffers on a hub per simulation; every reader gets every fact; IDs are the simulation plus a
  sequence, stable on replay.

What was missing was a program that shows the slice's runnable result, so RunicServer gained `--ecs-demo`. It logs:
entities at 64-bit positions far from the origin with their 3D cell keys, a world the registry does not know rejected,
one fact read by two consumers with the same ID, a state of each category set, read and cleared through the API, and
hot and content flags timed on 2,000 entities. The CTest `programs.runic_server_ecs` checks each line.

## How to read it

1. `ECS/ARCHITECTURE.md` (state declarations, the categories table and the benchmark).
2. `Spatial/ARCHITECTURE.md` (coordinate spaces, cell keys, the registry) and `Events/ARCHITECTURE.md`.
3. `Engine/Programs/RunicServer/EcsDemo.cpp`: the four of them used together.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/bin/RunicServer --quit-after 1 --ecs-demo
```

## Decisions taken in the slice

1. **Kept as built.** The four packages match RunicDocs v5; nothing was rewritten.
2. **The runnable result is a RunicServer flag**, like slice 6's `--clock-demo`, so the owner can see it without
   reading tests.

## Verification

- Every preset passed with the demo in the tree: debug 626 (before the demo's CTest), ci-gcc and ci-clang 627 each
  with no warning, headless 480, asan 432, tsan 433, shipping 565.
- `programs.runic_server_ecs` passes; its log in a debug build:

```
RUNIC: ecs demo: 3 entities with a world position
RUNIC: ecs demo: entity at (1000000.37, -2500.25, 4000000.01) is in cell (15625, -40, 62500)
RUNIC: ecs demo: entity at (-8000000.50, 12000.00, 3.00) is in cell (-125001, 187, 0)
RUNIC: ecs demo: world 7 rejected: world 7 is not registered
RUNIC: ecs demo: the first consumer read fact 42 (simulation 1, sequence 1)
RUNIC: ecs demo: the second consumer read fact 42 (simulation 1, sequence 1)
RUNIC: ecs demo: set: hot flag true, relation true (target is the mount: true), content flag true, value true = 250, derived true
RUNIC: ecs demo: cleared: hot flag false, relation false, content flag false, value false
RUNIC: ecs demo: 2000 entities: hot flag set and clear 993 ns (1.986 ms per tick), content flag set and clear 477 ns (0.954 ms per tick)
```

  The timings are a debug build's (no optimization); ECS's ARCHITECTURE.md records the benchmark's optimized numbers.

## Open items for the owner

- WORLD-1's decisions from the preview still await you (Spatial's ARCHITECTURE.md): cell and sector sizes in whole
  metres; a world's origin is where its cell grid starts; "exact" defined for local coordinates of zero or at least
  1 cm inside 8,388 km; `WorldTransform` and `Region` in Spatial; `InstanceId` 0 is the world's own copy.
- A `Core::kIdentityRotation` would let modules other than Core name GLM's identity rotation in public headers
  (Spatial builds `kNoRotation` from four numbers).

## Hours

About 1 hour on 17 December 2026 (review, the demo and its CTest, this note).
