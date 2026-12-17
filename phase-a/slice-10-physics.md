# Slice 10 · Physics

Packages: PHYS-1 ([#23](https://github.com/PedroVicente98/RunicEngine/issues/23)), PHYS-2
([#24](https://github.com/PedroVicente98/RunicEngine/issues/24)), SIM-8
([#196](https://github.com/PedroVicente98/RunicEngine/issues/196)), CLI-2
([#22](https://github.com/PedroVicente98/RunicEngine/issues/22)). Slice issue
[#322](https://github.com/PedroVicente98/RunicEngine/issues/322). Done on 17 December 2026, on `stage-a-part-2` (cut
from `phase/a` at `dbcaa4f`, the owner's request of 17 December):

| Package | Commits |
| --- | --- |
| PHYS-1, PHYS-2, SIM-8 | `3ed817d` reviewed and kept |
| CLI-2 | `6e7ae4c` contract, `3d57977` code, `28020ba` RunicClient's `--walk`, `e9c2cdb` the walk CTest's pattern |

## What was built

The slice's kind is "Godot replaced": in the preview the walk ran inside Godot; now it runs on SDL3 and the Runic
renderer.

- **PHYS-1 and PHYS-2** (Jolt 5.6 in double precision behind Runic types; CharacterVirtual capsules that walk, climb
  steps, stop at walls, fall and ride platforms) already matched RunicDocs v5 and were kept.
- **SIM-8** (the physics bridge: transforms and handles in Flecs, the sync on each side of the step, bodies that follow
  their entities at barriers, contacts as facts) was kept.
- **CLI-2, reviewed against RunicDocs › UI, input and animation › Input** (decided 6 December):
  - a key is bound by its **place** on the keyboard (its scancode), so "forward" on W's place stays under the same
    finger on AZERTY, where that key types Z;
  - a binding may ask for the **letter** instead (`LetterInput`), when the letter matters; a key's release lets go of
    the letter it typed when pressed, even if the layout changed in between;
  - **input contexts**: an `InputMap` is one context's action map, and the Input layer keeps a stack of contexts that
    starts with one. Every context in the stack receives every event; popping one releases its actions and stops its
    builders. Priorities and consumption come later without changing the API.
- **RunicClient `--walk`** is the runnable result: a capsule walks on a 64 m terrain mesh 8,600 km from the world's
  origin, with a step it climbs, a ledge it does not, a wall and three crates it pushes. W A S D (by place), Shift+W,
  Space, R and a click; the camera follows. `--walk-script` presses R, Space and R by itself for the CTest.

![The capsule mid-jump by the wall, 8,600 km out](slice-10-walk.png)

## How to read it

1. `Client/Public/InputMapping.hpp` (the key rule in its opening comment) and `InputLayer.hpp` (contexts).
2. `Client/Source/InputMapping/InputMap.cpp`: `Feed` (place and letter) and `Remap`; `InputLayer.cpp`.
3. `Physics/Public/PhysicsWorld.hpp`, then `Simulation/Public/PhysicsBridge.hpp` (unchanged since the preview).
4. `Programs/RunicClient/WalkScene.cpp` and `Main.cpp`'s `--walk` stack: Window, Input, Simulation, the walk scene,
   Presentation, the debug scene.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/bin/RunicClient --walk            # W A S D walk, Shift+W runs, Space jumps, R walks on its own
ctest --preset debug -R runic_client_walk       # the scripted walk: 12.4 m, one jump, ends on the ground
```

## Decisions taken in the slice

1. **The place is SDL's scancode and the letter SDL's key code.** RunicDocs says "GLFW key code plus scancode"; the
   window is SDL3 (slice 1), whose scancodes are the USB usages and already name physical places.
2. **Every context in the stack receives every event** until priorities come; the first context is never popped.
3. **No key names in the Client.** RunicDocs: the name comes from the layout when shown. Showing it needs the window
   (SDL's `SDL_GetKeyName`), so a `Window::KeyName` is a later Window addition (an interface change, reported here,
   not made: one package writes one module). The controls editor (EDT-24, slice 15) is its first user.
4. **The Input layer sits under the world's layers** in `--walk`, so a frame's commands reach the same frame's ticks.

## Verification

All seven presets with the GPU and the validation layer required (`RUNIC_TEST_REQUIRE_GPU=1`,
`RUNIC_TEST_REQUIRE_VALIDATION=1`), one preset at a time at `-j 4` (the first run was stopped by the system for low
memory):

| Preset | Tests |
| --- | --- |
| debug | 694 (the walk CTest failed on its first pattern; fixed in `e9c2cdb` and passing) |
| ci-gcc | 694 (the same; passing after reconfiguring) |
| ci-clang | 694, no warning |
| headless | 495 (`checks.repository_math` flagged slice 11's files being written during the run; passing) |
| asan, tsan | 447 each |
| shipping | 600 |

The walk drawn on the GPU with validation on: no validation message, 7 shapes made once, 170 updates in 200 frames.

## Open items for the owner

- `Window::KeyName` for showing a key's name in the player's layout (decision 3).
- RunicDocs' Input text says GLFW; the window is SDL3 (your `docs/window-sdl3` branch covers it).

## Hours

About 2 hours on 17 December 2026.
