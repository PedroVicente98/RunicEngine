# RunicClient

The Engine's own game-agnostic client, with neutral `engine:` test content. Engine slices show their client results
here; in development it loads a game's Shared and Client modules (GMOD-1), and with none it runs the Engine's own
scenes. Never shipped.

- **Status:** slice 3 (Shaders). The stack, bottom to top: the window layer (WIN-1, SDL3), the triangle layer
  (`TriangleLayer.hpp`, `.cpp`: a Runic::Renderer device on the window draws a triangle whose tint shifts over time;
  its GLSL is `Shaders/triangle.glsl`, compiled to SPIR-V at build time by `runic_renderer_bake_shader` (REN-2)) and
  the event log layer.
  `--quit-after <frames>` stops it; `--headless` opens no window and draws nothing; with no Vulkan GPU it logs why
  and runs on. CTest: `programs.runic_client`, `programs.runic_client_headless`, `programs.runic_client_draws`
  (60 frames on SDL's offscreen driver, no validation message). `RUNIC_GPU=<index>` picks the GPU.
- The preview's scenes (the debug demo, the moving entities, the walk on terrain, the spatial scene) were drawn by
  Godot and left with it; they return on the Runic renderer in slices 5, 8, 10, 11 and 14.
- **Next:** REN-3 (slice 4) draws textured meshes through the storage.

A program is a composition root, not a module: no catalog row and no `Public/`. It defines `CreateApplication` for the
Engine's entry point and stacks layers that modules supply. See [Engine/Programs](../README.md).
