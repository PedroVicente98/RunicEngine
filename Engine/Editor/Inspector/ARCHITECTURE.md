# Runic::Inspector — module contract

Group: Editor · Target: `Runic::Inspector` · Headless: never shipped · First package: EDT-3 (slice 11).

Sources (RunicDocs): Repositories, build targets and processes › Engine modules (the row: "the editor's property
inspector over component field descriptions and Inspectors"); Modules, work packages and the implementation contract
(EDT-3); Tools (Engine) › the inspection table (Physics: bodies, properties, what the server sees); Debug drawing
(Engine) › Physics debug view; Render data, extraction and world UI › the physics geometry kind. The owner placed EDT-3
in this module on 17 December 2026 (its package row names none).

Status: **EDT-3 implemented** (Phase A, slice 11): the Physics Panel's model, ported from the preview's GodotTools
(GDT-3) without Godot, and the Physics Panel on EditorUI's panel API. Each with its acceptance tests.

## Purpose

The data a module offers for inspection is an Inspector, in that module and registered in Core; its editor screen is a
Panel, in the editor (RunicDocs › Concurrency and names; Tools › Inspectors). This module holds the editor's property
inspector and the Panels. EDT-3 adds the first, the Physics Panel, in slice 11: before Core's registry (CORE-9) and the
Simulation's Inspectors (SIM-10, slice 16), so the Panel reads the physics through its own model,
`PhysicsPanelModel`, over a runtime in the same process. The model is not an Inspector and does not take the name:
`PhysicsInspector` is SIM-10's, in the Simulation. When SIM-10 lands, the PhysicsInspector takes over what the model
reads, and the Panel reads the Inspector's records (locally and through the attach); the model goes.

## Public API

Namespace `Runic::Inspector`.

| Header | Holds | Since |
| --- | --- | --- |
| `PhysicsPanelModel.hpp` | `PhysicsSummary`, `InspectedProperty`, `InspectedBody`, the property names `kBody...Property`, `ServerViewSettings`, `ServerViewStats`, `PhysicsPanelModel` (`Summary`, `Bodies`, `Inspect`, `Pick`, `Select`, `Selected`, `DrawServerView`); the defaults `kDefaultBodyListLimit` (500), `kDefaultInspectRadiusM` (250 m), `kDefaultPickDistanceM` (1 km), `kSelectedBodyColor`, `kSelectionPaddingM` | EDT-3 |
| `PhysicsPanel.hpp` | `PhysicsPanel` (an `EditorUI::Panel`: `ServerViewOn`, `SetServerViewOn`, `ServerView`, `IsPicking`, `StartPick`, `FinishPick`, `ListedBodies`), `ViewCenter`, `kPhysicsPanelId` (`engine:physics`), `kPhysicsPanelTitle`, `kPhysicsPanelMenu` | EDT-3 |
| `PhysicsPanel.hpp` | `PhysicsPanel::ClickSelects`, `SetClickSelects`: "Select with a click in the viewport", on by default (every viewport click picks; off, the "Pick a body" button arms one click); the shapes and the selected body's values can be selected and copied | 18 December 2026 |

**The inspection rule:** an inspector reads a `SimulationRuntime` between its steps, on the thread that steps it, and
never changes it; what it selects is its own. Every position it shows is a 64-bit world position, never a float offset.

**The physics rule** (EDT-3): bodies are listed near a point (the editor camera's) in handle order; a body is
inspected as its shape, kind, half extents, motion, layer, position, rotation, velocity, friction, restitution, state,
sensor and owner; a ray picks the nearest box or sphere by its exact shape, a capsule by its box, and no mesh (a mesh is
picked from the list until Physics has ray queries, PHYS-5). The "see what the server sees" layer is the physics
world's own debug view (PHYS-3) around the frame's origin, over the visuals (the overlay batch) or depth-tested, with
the selected body's bounds on top in magenta; it lines up with the gameplay shapes to the tenth of a millimetre far from
the world's origin.

**The Panel rule:** the Physics Panel draws the model with ImGui inside the shell's window for it, docked on the right.
It owns the layer's switches and the pick request; the viewport that owns the camera reads them each frame, draws the
layer through the renderer's physics layer (REN-4's `DebugLayer::Physics`) and turns its next click into a ray while a
pick is asked.

## Owns

- The Physics Panel's model's text, its selection and the server view's geometry for one runtime.
- The Physics Panel: its switches, its list, the pick request.

## Does not own

- The physics world, its debug view and its descriptions (Runic::Physics, PHYS-3); the simulation (Runic::Simulation).
- Drawing the geometry (Runic::Renderer's physics layer) and the viewport, its camera and its clicks (the RunicEditor's
  Viewport panel; later Runic::Viewport).
- The client's physics layer: a client program extracts the same debug view into `RenderFrame::physics` (a reusable
  extractor is CLI-11, slice 24).

## Allowed dependencies

Catalog row: any module (the editor's rows allow any), third party ImGui. EDT-3 links EditorUI (PUBLIC: the Panel
is an `EditorUI::Panel`), Simulation (PUBLIC: the model reads a `SimulationRuntime`, whose Physics types it returns) and
ImGui (PRIVATE, for the Panel's drawing).

## Forbidden dependencies

Jolt, Flecs and every library type in a public header; RunicPlatform and RunicGame.

## Threading and tick model

Everything runs on the editor's main thread, between the local world's steps (the simulation runs on the main thread
today). A Panel draws during the shell's update.

## Data ownership

The inspector holds a reference to the runtime and its selection. The Panel holds a reference to the inspector and its
switches. The runtime outlives both.

## Integration points

- The RunicEditor makes a `PhysicsPanelModel` over its local world and adds a `PhysicsPanel` to the shell; its Viewport
  panel draws the server view into the renderer's physics layer and answers picks.
- RunicClient's `--walk` draws the same view (PHYS-3 directly) into its frames' physics geometry.

## Where the code lives

- `Source/Physics/PhysicsPanelModel.cpp`: the model (from the preview's GodotTools, GDT-3).
- `Source/Physics/PhysicsPanel.cpp`: the Panel.

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| EDT-3 | Physics inspection: the physics Panel, selectable bodies with their properties, the physics geometry layer (DebugGeometry from PHYS-3, with cached meshes for large shapes) and the "see what the server sees" layer in the client and the editor viewport | Bodies are selectable with their properties; cooked collision draws over the visual and lines up with gameplay shapes | **Implemented** (Phase A, slice 11): `RunicInspectorTests` passes with the tests below; the RunicEditor's CTest checks the Panel and the layer |

EDT-3's acceptance tests (`RunicInspectorTests`): `PhysicsPanelModel.*` (**a body's properties in world space far from
the origin**; the bodies near a point in handle order; **the nearest body a ray meets**, a turned box by its own shape,
a mesh left to the list; a gone body unselected; **the server view over the visuals or depth-tested**; **the selected
body's bounds on top**; **collision lines up with a gameplay shape 8,600 km out within 0.1 mm**; nothing without
physics); `PhysicsPanelTest.*` (the Panel's place; the bodies near the camera; **a pick in the viewport selects the
body** and a pick that meets nothing clears it).

Decisions taken in EDT-3 that await the owner: the module (asked and answered); the Panel's data comes from its own
model (`PhysicsPanelModel`), not named an Inspector, until SIM-10's PhysicsInspector (RunicDocs: an Inspector lives in
its module and is registered in Core); the editor's local world gives each shaped entity a body and leaves the bodies
out of its scene; the server view is on and over the
visuals at the start; a mesh is not picked by a ray until PHYS-5; the client's physics extractor lives in RunicClient
until CLI-11 (the preview's decision D7).

## Future extensions

- SIM-10 (slice 16): the Simulation's PhysicsInspector in Core's registry (CORE-9) replaces `PhysicsPanelModel`; the
  Panel reads its records, locally and through the attach.
- Scene: a way to say a component is made at run time and never saved (an interface change for SCENE; the RunicEditor
  stands in for it in slice 11).
- Ray queries in Physics (PHYS-5), so a mesh is picked by a click.
- The property inspector over component field descriptions and editable fields (EDT-18), and the Inspectors of other
  modules read the same way through the attach (EDT-13).
