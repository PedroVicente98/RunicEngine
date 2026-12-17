# Slice 13 · Worker pool

Packages: PHYS-4 ([#32](https://github.com/PedroVicente98/RunicEngine/issues/32)) and SIM-3
([#33](https://github.com/PedroVicente98/RunicEngine/issues/33)). Slice issue
[#153](https://github.com/PedroVicente98/RunicEngine/issues/153). Done on 17 December 2026, on `stage-a-part-2`, before
slice 12 (slice 12 waited for your choice of pins; nothing in slice 13 needs it). Commit: `988db4e` (reviewed, kept).

## What was built

Nothing new: the slice's kind is "Same", and the preview's code already matches RunicDocs v5.

- **PHYS-4**: Jolt's `JobSystemWithBarrier` on the Core worker pool (`Physics/Source/JobSystem`), so Jolt never owns a
  thread. A step on the pool matches one on the stepping thread to the bit, and a test counts the process's threads
  before and after.
- **SIM-3**: work inside a phase split across the pool in chunks that depend only on the count, per-worker output
  buffers merged by loop, chunk and push order, and the physics step through PHYS-4.
- **The runnable result** is RunicServer's `--parallel-demo`: 2,000 movers and a physics pile of crates and walkers,
  every step split across the workers, logging a hash of the whole scene at realtime tick 60.

## How to run it

```sh
./build/debug/bin/RunicServer --quit-after 150 --parallel-demo --simulation.workers=4
ctest --preset debug -R "programs.runic_server_parallel|PhysicsJobSystem|Parallel"
```

On 4 workers: `state a3f78abc556b028c; 2159 movers, 23342 hits, 1029 died, 188 spawned, 100 crates and 6 walkers in
physics`; the CTest runs 1, 2 and 4 workers and requires the same state.

## Verification

All seven presets with the GPU and the validation layer required, one at a time at `-j 4`, every test passing:
debug, ci-gcc and ci-clang (no warning) 710 each, headless 495, asan and tsan 447 each, shipping 602.

## Hours

Under an hour on 17 December 2026.
