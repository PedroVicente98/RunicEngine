# RunicClient

The Engine's own game-agnostic client, with neutral `engine:` test content. Engine slices show their client results
here; in development it loads a game's Shared and Client modules (GMOD-1), and with none it runs the Engine's own
scenes. Never shipped.

- **Status:** slice 10 (Physics). Slice 5 (Debug drawing and the overlay): The stack, bottom to top: the window layer (WIN-1, SDL3),
  the debug scene layer (`DebugSceneLayer.hpp`, `.cpp`) and the event log layer; in development builds the
  development overlay (DEV-1) above them all. The debug scene layer draws, through Runic::Renderer's SceneRenderer, a
  lit cube on a plane under a sun with its shadow (REN-3), and Core's debug drawing over it (REN-4): a grid, axes,
  a capsule, a sphere, an arc volume, a box, a ray turning with time, a filled triangle and pane with opacity, labels
  in the world and a title always on top. Its OnDevUI shows the camera and a switch for the title's batch.
- **Controls:** F4 switches the camera (since 18 December 2026): orbit (right drag turns, the wheel comes closer,
  middle drag or W A S D moves the target), fly (hold the right button to look, W A S D Q E move, Shift faster, the
  wheel sets the speed) and first person (the mouse is held by the window; W A S D walk at eye height, Space and C up
  and down, Esc lets the mouse go); the Debug scene window has the same switch. F1 shows and hides the overlay, F2 the
  debug shapes, F3 cycles the view mode (Normal, Unshaded, Wireframe, Overdraw). A shipping build
  (`RUNIC_ENGINE_DEVELOPMENT` off, the `shipping` preset) has no overlay and no ImGui.
- **CPU timeline** (slice 6, DEV-4): in development builds the main thread joins a timeline and the overlay's Trace
  window shows the previous frame's zones (`Application.Frame` and its parts, the debug scene's update and render).
- **Moving entities** (slice 8, `--moving-entities`, `MovingEntities.hpp`, `.cpp`): the stack becomes the window
  layer, the Simulation layer (a local `SimulationRuntime`), the moving-entities layer, the Presentation layer
  (CLI-1: the camera and the debug-shape extractor) and the debug scene layer, which draws the frames alone: each
  frame it reads the newest RenderFrame, hands its shapes to the renderer's presenter (REN-5) and draws them from the
  frame's camera and 64-bit origin. Sixteen walkers patrol squares, steered only by commands (a 20 Hz driver queues
  them, the Commands phase applies them, the Movement phase moves the walkers); four crates and the ground stand
  still. The scene stands 20 km from the world's origin and the camera circles it; the layer's development window
  shows the shapes held, what the last frame changed, the origin and the cell offsets.
- **Walk** (slice 10, `--walk`, `WalkScene.hpp`, `.cpp`): the stack becomes the window layer, the Input layer (CLI-2),
  the Simulation layer with physics enabled (SIM-8), the walk scene layer, the Presentation layer and the debug scene
  layer. A capsule (a Jolt CharacterVirtual, PHYS-2) walks on a 64 m terrain mesh 8,600 km from the world's origin: flat
  in its middle with hills around, a 0.3 m step it climbs, a 0.6 m ledge it does not, a wall, three crates it pushes.
  W A S D walk relative to the camera behind it (keys by place: Z Q S D on AZERTY), Shift+W runs, Space jumps, R walks
  on its own, a click marks. `--walk-script` presses R, Space and R by itself. Slice 11 (PHYS-3, EDT-3): the physics geometry
  Physics extracts near the camera is drawn by the renderer's physics layer (the overlay's "Physics geometry" switch);
  the walk window's "See what the server sees", or `--server-view`, draws it over everything.
- **Spatial** (slice 14, `--spatial`, `SpatialScene.hpp`, `.cpp`): the stack becomes the window layer, the Simulation
  layer, the spatial scene layer, the Presentation layer and the debug scene layer. 150 walkers drift through a 200 m
  box 6,400 km out, from a cave under the ground to an island in the sky; WORLD-2's sparse index holds their cells, a
  query a tick (sphere, box, ellipsoid) is checked against testing every walker, and the volumes (a cave, a rule area,
  an indivisible island, a deck that circles as a Physics sensor would) are drawn with the cells and the query.
- **Cooked world** (slice 12, COOK-1 and IMP-1, `--cooked <folder> [--cooked-spawn x,y,z]`, `CookedWorld.hpp`,
  `.cpp`): the walk on a folder runic-cook wrote. `LoadCookedWorld` reads every cell of its catalog through
  Runic::Assets; the debug scene layer draws each placement's mesh through the renderer as an instance in its render
  cell (REN-5's `CreateInstance(mesh, cell, transform)`, so 8,600 km out keeps full precision; each cooked triangle
  reversed to the renderer's clockwise front face; one grey material until textures come), and the walk scene puts
  the capsule on the placements' cooked collision and the colliders, from the spawn point relative to the first
  cell's origin, instead of its built-in terrain. A mirrored placement draws and is walkable.
- **Flags:** `--quit-after <frames>` stops it; `--headless` opens no window and draws nothing; `--screenshot
  <file.ppm>` writes the scene's last frame (without the overlay) when it stops; `--text-input` logs an input
  method's text; `--moving-entities` draws slice 8's scene; `--walk` slice 10's; `--spatial` slice 14's; `--cooked <folder>` slice 12's (`--walk-script` works with it); `--tracy` (development builds) starts Tracy so the Tracy profiler can connect on localhost. With no Vulkan GPU it logs why and runs on. `RUNIC_GPU=<index>` picks the GPU.
- **CTest:** `programs.runic_client`, `programs.runic_client_headless`, `programs.runic_client_draws` (60 frames on
  SDL's offscreen driver with the overlay on, no validation message), `programs.runic_client_moving` (120 frames of
  the moving entities: 21 shapes made once, the walkers updated, commands applied, no validation message),
  `programs.runic_client_walk` (headless: the scripted walk goes 12.4 m, jumps once and ends on the ground),
  `programs.runic_client_spatial`, `programs.runic_client_cooked` and `programs.runic_client_cooked_mirrored` (slice
  12: runic-cook's test project drawn on the offscreen driver and walked by the script, on the original placement and
  on the mirrored one; each ends on the ground, no validation message).

A program is a composition root, not a module: no catalog row and no `Public/`. It defines `CreateApplication` for the
Engine's entry point and stacks layers that modules supply. See [Engine/Programs](../README.md).
