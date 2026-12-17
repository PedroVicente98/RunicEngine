# RunicClient

The Engine's own game-agnostic client, with neutral `engine:` test content. Engine slices show their client results
here; in development it loads a game's Shared and Client modules (GMOD-1), and with none it runs the Engine's own
scenes. Never shipped.

- **Status:** slice 5 (Debug drawing and the overlay). The stack, bottom to top: the window layer (WIN-1, SDL3),
  the debug scene layer (`DebugSceneLayer.hpp`, `.cpp`) and the event log layer; in development builds the
  development overlay (DEV-1) above them all. The debug scene layer draws, through Runic::Renderer's SceneRenderer, a
  lit cube on a plane under a sun with its shadow (REN-3), and Core's debug drawing over it (REN-4): a grid, axes,
  a capsule, a sphere, an arc volume, a box, a ray turning with time, a filled triangle and pane with opacity, labels
  in the world and a title always on top. Its OnDevUI shows the camera and a switch for the title's batch.
- **Controls:** right mouse button drag turns the camera, the wheel zooms; F1 shows and hides the overlay, F2 the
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
- **Flags:** `--quit-after <frames>` stops it; `--headless` opens no window and draws nothing; `--screenshot
  <file.ppm>` writes the scene's last frame (without the overlay) when it stops; `--text-input` logs an input
  method's text; `--moving-entities` draws slice 8's scene; `--tracy` (development builds) starts Tracy so the Tracy profiler can connect on localhost. With no Vulkan GPU it logs why and runs on. `RUNIC_GPU=<index>` picks the GPU.
- **CTest:** `programs.runic_client`, `programs.runic_client_headless`, `programs.runic_client_draws` (60 frames on
  SDL's offscreen driver with the overlay on, no validation message), `programs.runic_client_moving` (120 frames of
  the moving entities: 21 shapes made once, the walkers updated, commands applied, no validation message).
- The preview's other scenes (the walk on terrain, the spatial scene) return on the Runic renderer in slices 10, 11
  and 14.

A program is a composition root, not a module: no catalog row and no `Public/`. It defines `CreateApplication` for the
Engine's entry point and stacks layers that modules supply. See [Engine/Programs](../README.md).
