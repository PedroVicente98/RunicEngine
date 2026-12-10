# RunicClient

The Engine's own game-agnostic client, with neutral `engine:` test content. Engine slices show their client results
here; in development it loads a game's Shared and Client modules (GMOD-1), and with none it runs the Engine's own
scenes. Never shipped.

- **Status:** slice 0 (Build without Godot) keeps it on the Engine's entry point with an empty layer stack and no
  window; `--quit-after <frames>` stops it (the CTest `programs.runic_client`). The preview's scenes (the debug demo,
  the moving entities, the walk on terrain, the spatial scene) were drawn by Godot and left with it; they return on
  the Runic renderer in slices 5, 8, 10, 11 and 14.
- **Next:** WIN-1 (slice 1) puts the window layer at the bottom of the stack.

A program is a composition root, not a module: no catalog row and no `Public/`. It defines `CreateApplication` for the
Engine's entry point and stacks layers that modules supply. See [Engine/Programs](../README.md).
