# Slice 11 · Physics view

Packages: PHYS-3 ([#27](https://github.com/PedroVicente98/RunicEngine/issues/27)) and EDT-3
([#281](https://github.com/PedroVicente98/RunicEngine/issues/281)). Slice issue
[#323](https://github.com/PedroVicente98/RunicEngine/issues/323). Done on 17 December 2026, on `stage-a-part-2`:

| Package | Commits |
| --- | --- |
| PHYS-3 | `3ccd18b` reviewed and kept |
| REN-4 (follow-up for EDT-3) | `0d32df1` the physics geometry layer |
| DEV-1 (fix) | `b7b232f` the overlay names the new layer (the client crashed without it) |
| EDT-3 | `4f3c70b` and `b83ee80` contract, `e752826` Runic::Inspector, `394c414` the programs, `31f0f6a` test cleanup |
| RunicDocs | `e4bd4b6` EDT-3's module (local, not pushed) |

## What was built

- **PHYS-3** (Jolt's debug interface inside Physics, written into Core's DebugGeometry as camera-relative lines and
  triangles, large shapes as cached meshes drawn by instances) already matched RunicDocs and was kept; its contract
  now names the Runic renderer as the drawer instead of GodotBridge.
- **The physics geometry layer** (REN-4 follow-up): `SceneRenderer::SetPhysicsGeometry` draws `RenderFrame::physics`
  with its own layer, `DebugLayer::Physics`, toggled apart from the debug shapes. Its Overlay batch draws over the
  scene: "see what the server sees".
- **EDT-3, Runic::Inspector** (your choice of 17 December): the Physics Panel (summary, the server view's switches,
  Pick, the bodies near the camera in a table, the selected body's properties in world space) and its model,
  `PhysicsPanelModel`, ported from the preview's GodotTools without Godot.
- **RunicClient `--walk`** now extracts the physics near the camera into the frame's physics geometry; the walk window's
  "See what the server sees", or `--server-view`, draws it over everything. The overlay page toggles the layer.
- **The RunicEditor** runs physics in its local world: every shaped entity gets a body of its shape (kinematic for the
  spinners). Inspect › Physics lists them; Pick, then a click in the Viewport, selects the body under it; the Viewport
  draws the server view while the Panel asks.

![The walk with --server-view: the cooked collision over the terrain, the wall, the step and the capsule](slice-11-server-view.png)

## How to read it

1. `Editor/Inspector/ARCHITECTURE.md`, then `Public/PhysicsPanelModel.hpp` and `Public/PhysicsPanel.hpp`.
2. `Source/Physics/PhysicsPanelModel.cpp` (the properties, the pick, the server view) and `PhysicsPanel.cpp` (ImGui).
3. `Renderer/Public/SceneRenderer.hpp` (`SetPhysicsGeometry`) and `SceneTypes.hpp` (`DebugLayer`).
4. `Programs/RunicClient/WalkScene.cpp` (`PhysicsGeometryExtractor`); `Programs/RunicEditor/LocalWorld.cpp`
   (`AddCollision`) and `EditorPanels.cpp` (`DrawServerView`, `Pick`).

## How to run it

```sh
./build/debug/bin/RunicClient --walk --server-view   # the collision over everything; F1 › Runic toggles the layer
./build/debug/bin/RunicEditor                        # Inspect › Physics: the bodies, Pick, the server view
ctest --preset debug -R "Inspector|DebugLayer|programs.runic_editor"
```

## Decisions taken in the slice

1. **The Panel's model is not an Inspector.** RunicDocs (Concurrency and names; Tools › Inspectors; SIM-10) puts an
   Inspector in the module it inspects, registered in Core: `PhysicsInspector` is SIM-10's, in the Simulation, in
   slice 16. Until then the Panel reads physics through `PhysicsPanelModel`, which takes another name and header so
   SIM-10's can land without a clash. I first named it PhysicsInspector, as the preview did, and renamed it the same
   day (`b83ee80`).
2. **The editor's bodies are made, not saved.** The local world makes them from the shapes when it is made, so the
   scene never holds them. Scene has no way to be told so; the RunicEditor reports the scene's "no codec saves it" for
   `engine:physics_body` as an info line instead of a warning (an interface change for SCENE, reported below).
3. **The server view starts on in the editor and off in the client**, so the walk looks as it did in slice 10 until
   asked.
4. **The client's physics extractor lives in RunicClient** until CLI-11's reusable extractors (the preview's decision
   D7).
5. **A mesh is not picked by a click** until Physics has ray queries against meshes (PHYS-5); it is still listed.

## Verification

All seven presets with the GPU and the validation layer required, one at a time at `-j 4`, every test passing:

| Preset | Tests |
| --- | --- |
| debug, ci-gcc, ci-clang (no warning) | 709 each |
| headless | 495 |
| asan, tsan | 447 each |
| shipping | 601 |

`RunicInspectorTests` holds 14 tests (11 for the model, 3 for the Panel); `DebugLayerTest.*` 11.

The RunicEditor's CTest checks the local world's 8 bodies and the server view's lines; RunicClient `--walk
--server-view` on the GPU with validation: 1,392 line vertices and 1 cached mesh (the terrain), no validation message.

## Open items for the owner

- Scene: a way to mark a component as made at run time and never saved (decision 2), for SCENE.
- The overlay crash (`b7b232f`) came from REN-4's new layer; it shows that DevOverlay had no test reading every layer.

## Hours

About 3 hours on 17 December 2026.
