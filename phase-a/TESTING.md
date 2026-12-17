# Testing Phase A up to G2

A guide for the owner's own test of everything built so far: slices 0 to 9, G1 and G2, on the branch `phase/a` of
RunicEngine and RunicGame (local only, not pushed). Each part says what to run, what you should see and what counts
as a problem. About two hours end to end; the builds are most of it.

Slices 10 to 14 come after this test. Some programs still carry code from the v4 preview that those slices review or
rewrite (RunicServer's `--cooked` and `--parallel-demo`): leave it out of this test.

## 0. Before you start

| What | Command or check |
| --- | --- |
| Branches | `git -C RunicEngine branch --show-current` and the same for RunicGame: both `phase/a` |
| Tools | CMake 3.24+, Ninja, GCC 13+ or Clang 18+, a Vulkan driver (`vulkaninfo --summary` lists your GPU) |
| Validation layer (optional, recommended) | Install `vulkan-validation-layers`, or `export VK_ADD_LAYER_PATH=<folder with VkLayer_khronos_validation.json>`. With it, the renderer logs `validation on`, and every warning it reports is a bug |
| Strict tests (optional) | `export RUNIC_TEST_REQUIRE_GPU=1 RUNIC_TEST_REQUIRE_VALIDATION=1`: GPU tests fail instead of skipping when the GPU or the layer is missing |
| Display | Wayland is the default. `SDL_VIDEO_DRIVER=x11` runs on X11 (XWayland); panels in their own OS windows need X11, Windows or macOS (SDL's Wayland backend cannot place windows) |

Report a problem with: the command, what you saw (a screenshot or the log lines starting with `RUNIC:`), and the GPU
line the renderer logs (`RUNIC: renderer: <GPU> (Vulkan …)`).

## 1. The Engine builds and its tests pass (slices 0 to 9)

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug   # 690 tests, all pass
```

Expect `100% tests passed`. A test that says `Skipped` ran without a GPU or a display: that is not a failure unless
you set the strict variables. Optional, slower: the presets `headless`, `asan`, `tsan`, `ci-clang` and `shipping`
(`cmake --preset X && cmake --build --preset X && ctest --preset X`).

Problems: any failed test, any compiler warning in `ci-gcc` or `ci-clang`.

## 2. Window and layers (slice 1)

```sh
./build/debug/bin/RunicClient                       # a window; resize it, close it
./build/debug/bin/RunicClient --headless --quit-after 10
SDL_VIDEO_DRIVER=x11 ./build/debug/bin/RunicClient
```

Expect: the window opens on Wayland and on X11; closing it ends the program with `stopped cleanly`. Headless opens no
window.

## 3. The renderer: device, shaders, the first lit scene, debug drawing (slices 2 to 5)

```sh
./build/debug/bin/RunicClient                       # the lit scene
RUNIC_GPU=1 ./build/debug/bin/RunicClient           # another GPU, by its index in the log
./build/debug/bin/RunicClient --quit-after 120 --screenshot scene.ppm
```

In the window:

| Key or mouse | Expect |
| --- | --- |
| Right drag, wheel | The camera orbits and zooms |
| F1 | The development overlay (ImGui): the Runic page with frame times and the Trace window |
| F2 | Debug shapes on and off |
| F3 | The view mode cycles: Normal, Unshaded, Wireframe, Overdraw |
| Resize, minimize, restore | No freeze, no validation message, no black frame after restore |

Problems: a validation message in the log (`RUNIC: renderer: validation reported` or `RUNIC: vulkan:`), tearing or
flicker, a crash on resize. Compare `scene.ppm` with `phase-a/slice-05-scene.png`.

## 4. The fixed-step clock, the ECS and moving entities (slices 6 to 8)

```sh
./build/debug/bin/RunicServer --quit-after 120 --clock-demo --simulation.workers=2
./build/debug/bin/RunicServer --quit-after 60 --simulation.wokers=2      # a typo: reported, exit code 1
./build/debug/bin/RunicServer --quit-after 1 --ecs-demo
./build/debug/bin/RunicClient --moving-entities                         # F1: the overlay
```

Expect:
- The clock demo reports ticks per domain at the end: hz60 120, hz30 60, hz20 40, hz10 20.
- The typo is named in the log, and `echo $?` gives 1.
- The ECS demo logs entities at 64-bit positions with their cell keys.
- `--moving-entities` shows sixteen walkers patrolling squares beside four crates on a ground, 20 km from the world's
  origin, with the camera circling. The motion is smooth at any window size. The overlay's "Debug scene" window
  shows the shapes held, what the last frame changed, the origin and the cell offsets.

Compare with `phase-a/slice-08-moving-entities.png`.

## 5. The RunicEditor (slice 9)

```sh
./build/debug/bin/RunicEditor
SDL_VIDEO_DRIVER=x11 ./build/debug/bin/RunicEditor       # for panels in their own windows
```

| Try | Expect |
| --- | --- |
| Look at the window | Outliner (left), Viewport with the local world (center), Inspector (right), Log and About (bottom), as in `phase-a/slice-09-editor-shell.png`; the spinners turn |
| Outliner: click an entity | The Inspector shows its components (WorldTransform, DebugShape, …) |
| Drag a tab to another dock or split | It docks there; close and reopen the editor: the layout is kept |
| On X11, drag a tab outside the main window | It becomes its own OS window, still drawn |
| The editor's own title bar | Drag moves the window, double-click maximizes, the three buttons work; `--system-title-bar` uses the system's |
| `--light` | The light theme on every panel |
| Project panel › New | Pick a name such as `MyGame`, the namespace `game`, a parent folder: the project is made from the runic-mmo template and opened. Its folder has `MyGame.runicproject`, `CMakeLists.txt`, `CMakePresets.json`, `World/`, `Source/`, `.vscode/` |
| The new project builds | In its folder: `cmake --preset debug` configures against this RunicEngine checkout |
| File › Save scene, with the project open | Writes `<project>/World/Local.runicscene`; open it in a text editor: readable text, one block per entity with a stable `@id` |
| Reopen it | `./build/debug/bin/RunicEditor --scene <project>/World/Local.runicscene`: the same world, no `RUNIC: scene:` problem in the log |
| Edit the file by hand | Change a position, or break a line. A position change shows on reopen. A broken line is reported with file:line, and the rest still loads |

The first second or two after start show only the title bar over an empty window, while the device starts and the
layout settles: longer with the validation layer or a busy machine. Panels that never appear are a problem.

Problems: a panel drawn blank or cut, a tab you cannot dock, a crash when closing a panel window, a scene that does not
come back the same.

## 6. RunicGame (G1 and G2)

```sh
cd ../RunicGame
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./Build/debug/bin/RunicGameClient                    # the Engine's window
./Build/debug/bin/RunicGameServer --quit-after 120   # headless, fixed 60 Hz
cmake --preset editor && cmake --build --preset editor && ctest --preset editor
./Build/editor/bin/RunicEditor --project RunicGame.runicproject
```

Expect:
- All tests pass.
- The RunicEditor built in RunicGame's tree opens RunicGame with no Engine version mismatch in the Project panel.
- It has one more panel, **RunicGame**, as a tab beside the Inspector. It lists the game's four modules: Editor linked
  in, the other three planned.
- File › Save scene writes `RunicGame/World/Local.runicscene`. Do not commit that file unless you want it as the
  game's first scene.
- The RunicEditor built in RunicEngine's own tree has no RunicGame panel, because the Engine names no game code.

## 7. What is not done yet (expected, not a bug)

- Windows and macOS have not been run. Everything was checked on Linux only (Wayland, and X11 through XWayland).
- The editor does not load or reload game code: it is linked in (GMOD-1, slice 29).
- Most components have no saving: per-component functions cover only what the editor's world uses, until ECS-3.
- No physics, import, cook, worker pool or spatial index: slices 10 to 14.
- Open question, in the slice 9 note: a project's namespace versus content IDs (only `engine:` and `game:`). Use
  `game` as the namespace for now.

When you are done, say what you found. Slices 10 to 14 continue after that.
