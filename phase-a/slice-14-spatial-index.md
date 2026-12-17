# Slice 14 · Spatial index

Package: WORLD-2 ([#34](https://github.com/PedroVicente98/RunicEngine/issues/34)). Slice issue
[#154](https://github.com/PedroVicente98/RunicEngine/issues/154). Done on 17 December 2026, on `stage-a-part-2`, before
slice 12. Commits: `a890262` (reviewed, kept), `b633a23` (RunicClient `--spatial`).

## What was built

- **WORLD-2** (the sparse 3D index of XZ columns holding only occupied Y cells; exact radius, box and ellipsoid
  queries; membership updates; authored volumes with point-in-volume queries, the volume kind choosing the backend)
  already matched RunicDocs and was kept. Its contract no longer names GodotBridge.
- **RunicClient `--spatial`**, the runnable result, ported from the preview (where Godot drew it): 150 walkers drift
  through a 200 m box 6,400 km out, from a cave under the ground to an island in the sky. The PostPhysics phase updates
  their membership; the Queries phase runs a sphere, box or ellipsoid query a tick, checked against testing every
  walker. The view draws the occupied cells, the walkers, the query with its count, the cave (a tunnel and a chamber),
  a rule area, the indivisible island with its bounds, and a deck that circles the scene (a volume that follows an
  entity, so a Physics sensor would back it).

![The spatial scene: cells, walkers, a sphere query, the cave, the rule area, the island and the deck](slice-14-spatial.png)

## How to run it

```sh
./build/debug/bin/RunicClient --spatial                 # the camera circles the scene once a minute
ctest --preset debug -R "runic_client_spatial|Spatial"
```

Headless, 300 frames: `150 walkers in 46 cells of 16 columns (152 cell changes), 150 queries matched testing every
walker (188 found, 0 differed), 198 walker positions inside the cave, volumes 4 (3 rule areas, 1 need a Physics body, 1
indivisible)`. On the GPU with validation: 400 frames, no validation message.

## Decisions taken in the slice

1. The preview's "quest area" volume kind is now `engine:demo_rule_area`: RunicDocs' name for the category, and no
   gameplay word in the Engine.

## Verification

All seven presets with the GPU and the validation layer required, one at a time at `-j 4`, every test passing:
debug, ci-gcc and ci-clang (no warning) 710 each, headless 495, asan and tsan 447 each, shipping 602.

## Hours

About an hour on 17 December 2026.
