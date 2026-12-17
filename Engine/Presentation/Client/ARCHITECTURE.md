# Runic::Client — module contract

Group: Presentation · Headless: **no** (presentation) · Target: `Runic::Client` (`runic_client`) · Packages: CLI-1 to
CLI-9

Source: RunicDocs › Architecture › Client runtime (Game on Engine); Render data, extraction and world UI (Engine, Game)
› Extraction; Repositories, build targets and processes (Engine modules); Modules, work packages and the
implementation contract (CLI-1, CLI-2); Development › Slice 8 · Moving entities; Engine gameplay APIs (Engine) › Mechanism and policy (input mapping with
modifiers). Status: **CLI-1 implemented** (slice 5, on the preview branch `preview/slices-3-11`): the Presentation
layer, the extractor registry, the debug-shape extractor and the client camera. **CLI-2 implemented** (slice 7, same
branch): input mapping, actions, presets and the command builder. Each with its acceptance tests. **CLI-1 reviewed**
(Phase A, slice 8): kept, with the frame read by Runic::Renderer instead of GodotBridge and shapes placed in render
cells (REN-5). **CLI-2 reviewed** (Phase A, slice 10): keys bound by their place (scancode) or, when asked, by the letter the
layout gives; input contexts in a stack that starts with one; the AppEvents come from the window layer (SDL3)
instead of Godot. The folder map is
[README.md](README.md); the slice briefs and walkthroughs are
[preview/slice-05-moving-entities.md](../../../preview/slice-05-moving-entities.md) and
[preview/slice-07-physics.md](../../../preview/slice-07-physics.md).

## Purpose

The client runtime: everything the client does between its world and the screen. CLI-1 builds the Presentation layer,
which once per frame places the camera, runs the registered extractors over the client world and publishes one
RenderFrame of plain render data; only the renderer reads that frame (Runic::Renderer's presenter and debug layer, in
the client program). The first extractor draws entities as debug shapes the presenter keeps between frames. CLI-2 adds the Input layer: the keys and mouse buttons no layer above it handled
(a UI) become the actions the Game names, in input contexts, through bindings with modifiers and chords in presets the Game defines,
and command builders turn the actions into the commands the simulation applies. Later packages add the Prediction
layer (CLI-3), the mesh, skinned, anchor, light and field extractors with interpolation (CLI-4 to CLI-8)
and the RunicBot runtime (CLI-9).

## Public API

Namespace `Runic::Client`. Headers are included by their path under `Public/`. No library types.

| Header | Holds | Since |
| --- | --- | --- |
| `ExtractorRegistry.hpp` | `ExtractionView` (the frame's origin, the camera's place, the draw distance, the frame number), `Extractor` (`Extract(view, frame)`), `ExtractorInfo`, `ExtractorRegistry` (`Register`, `Emplace`, `Count`, `Describe`, `Find`, `Run`), and the metric names `kExtractTimeMetricPrefix`, `kFramesExtractedMetric` | CLI-1 |
| `DebugShapes.hpp` | The components `DebugShape` (kind, size, offset, color) and `RenderIdentity` (the entity's `RenderInstanceId`), their names `engine:debug_shape` and `engine:render_identity`, `RegisterClientComponents`; `DebugShapeExtractor` (`engine:debug_shapes`) and `DebugShapeStats` | CLI-1 |
| `ClientCamera.hpp` | `CameraLens`, `kDefaultEye`, `kDefaultTarget`, `ClientCamera` (`LookAt`, `Follow`, `StopFollowing`, `SetLens`, `Update`, `Eye`, `Target`, `ViewFrom`) | CLI-1 |
| `PresentationLayer.hpp` | `PresentationLayer` (an `Application::Layer`: `Extractors`, `Camera`, `FramesWritten`), `PresentationLayerSpec` (frames, world, metrics), `kPresentationLayerName` | CLI-1 |
| `InputMapping.hpp` | `ActionId`, `InputDevice` (`Key`, `Letter`, `MouseButton`), `InputKey` (`KeyInput` by place, `LetterInput` by letter, `MouseInput`), `kMaxChordKeys` (4), `InputBinding` (`Bind`, `Chord`), `InputPreset`, `InputMap` (`AddAction`, `FindAction`, `ActionName`, `ActionCount`, `AddPreset`, `UsePreset`, `ActivePreset`, `Bindings`, `Feed`, `ReleaseAll`, `IsHeld`, `Presses`, `Releases`, `WasPressed`, `WasReleased`, `EndFrame`); `MovementActions`, `MovementDirection`, `WorldMovement` | CLI-2 |
| `InputLayer.hpp` | `InputLayer` (an `Application::Layer`: `Map`, `PushContext`, `PopContext`, `FindContext`, `ContextCount`, `AddCommandBuilder`), `CommandBuilder`, `kInputLayerName` (`Input`), `kFirstInputContextName` (`engine:default`) | CLI-2 |

**The frame rule:** a frame is the camera's. Its origin is the camera's eye; the camera and the debug geometry are
32-bit offsets from that origin, and each shape instance is a render cell and a 32-bit offset inside it (Core's
`RenderCell.hpp`), so a shape never follows the camera. The frame alone describes what is drawn: the renderer needs
nothing else, and nothing above the Presentation layer reads the world. The layer empties the frame's debug geometry before its extractors run (the slot
still holds what it carried three frames ago); every other kind is emptied by its one writer.

**The shape rule:** an entity is drawn as a debug shape when it has a `Spatial::WorldTransform`, a `DebugShape` and a
`RenderIdentity`, and its shape's center is within the draw distance (the lens's far plane) of the camera. The
extractor writes it through a `RenderData::ShapeInstanceWriter`, so a shape that did not move in the world is
unchanged however the camera moves, and a frame in which nothing moved keeps its revision.

**The binding rule** (CLI-2): a binding holds while every key of its chord (one to four keys or mouse buttons) is
down and at least its modifiers are held. Of the bindings that hold, one that another holding binding covers (whose
keys and modifiers include its own, and more) does not count: Shift+1 is its own action and not also 1's, and the
chord Q+E is not also Q's or E's, while W still walks with Shift held when nothing binds Shift+W. An action is held
while one of its counting bindings holds. Its presses and releases since the last frame are counted, so a tap shorter
than a frame is a press and a release; a key's repeats are not presses. The Engine names no action and binds no key:
actions are registered by `namespace:name`, and the Game's presets bind them; the player picks a preset, and
switching releases everything.

**The key rule** (CLI-2; RunicDocs › UI, input and animation › Input): a key is bound by its place on the keyboard,
its scancode (SDL's, the USB usage named after the US layout), so a binding to W's place lands under the same finger
on AZERTY (where it types Z) and on any other layout. A binding may ask for the letter instead, the key code the
current layout gives, when the letter matters (I for an inventory). A key event puts both its place and its letter
down; its release lets go of the letter it typed when pressed. The name shown for a key comes from the layout when it
is shown, by whoever shows it; the map stores no name.

**The context rule** (CLI-2): an `InputMap` is one input context's action map. The Input layer keeps a stack of active
contexts, `namespace:name` each, that starts with one and whose first is never popped. Every context in the stack
receives every event; popping one releases its actions and stops its builders. Priorities and a context that consumes
input (RunicDocs: Unreal's Enhanced Input) come later without changing this API.

**The input rule** (CLI-2): the Input layer sits below the layers that draw UI (the development overlay, later the
Game's UI) and ignores an event a layer above handled; it handles none itself. Losing the window's focus releases
every action, since the releases of keys held then may go to the UI and never come. Once per update the layer runs its
command builders in the order they were added, then ends the map's frame. A builder only pushes commands into the
simulation's command queues: input changes the world only in the Commands phase (SIM-2's command rule).

## Owns

- The Presentation layer's order of work in a frame: the camera, then the frame's origin and view, then the
  extractors in registration order, then the publish.
- The extractor registry: names, order, timings.
- The debug-shape extractor and its two components.
- The Input layer, its `InputMap` (actions, presets, the keys down and the modifiers held, the actions' states) and
  its command builders (CLI-2); the movement helpers that turn four actions into a ground direction relative to the
  camera.
- The client camera: its 64-bit eye and target, following an entity, the lens, and the view's rotation (computed from
  the 64-bit direction, so it is as exact at any distance from the world's origin).

## Does not own

- The RenderData types, the exchange and the shape-instance writer (Runic::Core, CORE-3 and the slice 5 addition).
- Drawing: Runic::Renderer, in the client program that reads the frames (REN-4's debug layer, REN-5's presenter and
  its camera-relative cells).
- The client world's content: in slice 5 a program's local `SimulationRuntime` (Runic::Simulation); later the world
  replication fills (Network, SIM-6) and the Prediction layer (CLI-3).
- Where an entity's `RenderInstanceId` comes from: the program or game that makes the entity; later the replicated
  `GlobalEntityId`.
- Key events and their scancodes and key codes: the window layer (Runic::Window, SDL3) posts them. A key's name in the
  player's layout, for showing it: the program that shows it (a `KeyName` in Window is a later Window addition).
- The commands and what they mean: each game or program defines its commands, its builders and the Commands-phase
  system that applies them; camera controls from input are a builder's or a program's (the RunicClient's walk scene
  follows the capsule); interpolation between snapshots (CLI-4, slice 22).

## Allowed dependencies

Catalog row: Application, Simulation, Network, Perception, Environment, Water, Animation, Audio, Assets. CLI-1 links
Application and Simulation (PUBLIC: the layer is an `Application::Layer`, and the client world, its components and
its queries are the Simulation's ECS and World types, which `Runic::Simulation` exposes publicly). Core's RenderData
comes through Application.

## Forbidden dependencies

Everything outside the row: Runic::Renderer and Window (the Client writes plain data; the program draws it),
Physics, the other SimulationCore and WorldSystems modules except through the Simulation, the Tools, RunicPlatform and
RunicGame. No third-party library.

## Threading and tick model

- The Presentation layer runs on the thread that runs the application's loop, after the layers below it (the
  Simulation layer, later Network and Prediction) and before the layer that draws. It is the exchange's one writer.
- Extractors read the world between simulation steps, when nothing changes it; they never write it. Their queries
  hold changes back while they iterate, so a stray write would wait, but none is made.
- Parallel extraction on the worker pool, into per-worker arenas merged in a fixed order, is a later extension
  (RunicDocs › Extraction › Parallel); CLI-1's extractors run one after another.
- The Input layer runs on the same thread: events are dispatched to it top-down at the start of a frame, its builders
  run in its update. Mapping an event allocates nothing once the map has seen as many keys down at once as it will.
- A frame allocates nothing once the extractors are warm: the frame's storage is reserved when the exchange is made,
  and the shape writer's when the extractor is made.

## Data ownership

The layer owns its registry, its camera and its count of frames. The registry owns its extractors. The exchange, the
world and the metrics registry belong to the program and outlive the layer. A frame belongs to the exchange; what an
extractor writes into it stays valid until the slot is written again.

## Integration points

- A client program makes a `RenderData::RenderFrameExchange`, pushes a `PresentationLayer` above its world's layers
  and below the layer that draws, which reads the newest frame and hands it to the renderer
  (`SceneRenderer::PresentShapes(frame.shapes)`, `Render` with the frame's camera and its origin), and registers
  extractors at setup: the Engine's
  `DebugShapeExtractor` under `kDebugShapeExtractorName`, and its own under `game:` names.
- Entities become visible by getting a `DebugShape` and a `RenderIdentity` (`RegisterClientComponents` registers
  them).
- A client program pushes an `InputLayer` below the layers that draw UI, registers its actions and presets on `Map()`
  (or on a context it pushes), picks a preset and adds its command builders; each builder pushes into a
  `Simulation::CommandQueue` drained in the Commands phase.
- The camera is placed with `LookAt` or made to follow an entity with `Follow`.
- Metrics, when a registry is given:

| Metric | Kind | Domain label | Meaning |
| --- | --- | --- | --- |
| `client.extract_time.<extractor>` | Timing | none | Time one extractor took to write a frame |
| `client.frames_extracted` | Counter | none | Frames the extractors wrote |

## Where the code lives

- `Source/PresentationLayer/PresentationLayer.cpp`: the layer's frame.
- `Source/Extraction/ExtractorRegistry.cpp`: the registry; `Source/Extraction/DebugShapeExtractor.cpp`: the
  components' registration and the extractor (one cached query over the three components; a distance cull against
  the camera; one `ShapeInstanceWriter`).
- `Source/Camera/ClientCamera.cpp`: the camera. A view straight up or down takes -Z as its up, as a map seen from above.
- `Source/InputMapping/InputMap.cpp`: the actions, presets and bindings, `Bind`, `Chord`, and the movement helpers;
  after every key or button change it lists the bindings that hold, drops the covered ones and counts each action's
  presses and releases. `Source/InputMapping/InputLayer.cpp`: the layer.

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| CLI-1 | Presentation layer and extractor registry; the first extractor writes entities as debug shapes; camera | Entities are drawn from the RenderFrame only | **Implemented** (slice 5, preview branch): `RunicClientTests` passes with the 21 tests below (18 where asserts are compiled out). Reviewed in Phase A's slice 8: kept; shapes in render cells; RunicClient's `--moving-entities` draws entities from the RenderFrame only (CTest `programs.runic_client_moving`) |
| CLI-2 | Input mapping, actions and command builder over the AppEvents the window layer forwards: modifiers, chords, press and release events, and the layouts and presets the Game defines; keys stored as a key code plus scancode, named from the layout when shown; an API with contexts, starting with one | Key presses become movement commands; a modifier plus a key maps to its own action; input the UI consumed never reaches them | **Implemented** (slice 7, preview branch). **Reviewed in Phase A's slice 10**: keys by place or letter, contexts; `RunicClientTests` passes with the 12 tests below; RunicClient's `--walk` (CTest `programs.runic_client_walk`) walks a capsule under scripted keys |
| CLI-3 | Prediction layer | | Not started (slice 14) |
| CLI-4 to CLI-8 | Mesh, skinned, anchor, light and field extractors | | Not started (slices 22, 23, 23a, 25a, 42a) |
| CLI-9 | RunicBot runtime | | Not started (slice 38) |

CLI-1's acceptance tests (`RunicClientTests`): `ExtractorRegistry.*` (each extractor runs once per frame in
registration order; found and described by name; timings and frames recorded) and `ExtractorRegistryDeathTest.*`;
`DebugShapeExtractor.*` (an entity thousands of km from the world's origin is drawn at its exact place, as its render
cell and the offset inside it, with its ID, kind, size and color; the offset turns with the entity; only entities with all three components
are drawn; the draw distance; a still world keeps its revision while the camera moves; a moving entity is listed as
changed); `ClientCamera.*` (the default view; exact far from the origin; straight down; following an entity until it
is gone) and `ClientCameraDeathTest.*`; `PresentationLayer.*` (one frame per update, seen from the camera; debug
geometry emptied every frame; the frame alone describes what is drawn, after the world is destroyed; the camera
follows an entity of the world; entities steered by commands in a `SimulationRuntime` are drawn where the
simulation put them) and `PresentationLayerDeathTest.*`.

CLI-2's acceptance tests (`RunicClientTests`): `InputMapping.*` (**key presses become movement commands the
simulation applies in its Commands phase, relative to the camera, diagonals of length 1; a modifier plus a key maps to
its own action, and a key with a modifier nothing binds still maps; a chord is its own action and not also its keys**;
a tap shorter than a frame is not lost and repeats are not presses; mouse buttons bind like keys; **input a layer above
handled never reaches the actions**; losing focus releases every action; presets are checked and switching releases
everything; movement follows the camera's heading 8,600 km out; a key is bound by its place whatever the layout; a
binding may ask for the letter instead; contexts stack, starting with one).

Decisions taken in CLI-2 that await the owner (also in the slice notes): the more specific binding wins (rather than an
exact modifier match); a chord holds while its keys are down, in any order; a preset is one flat list of bindings and
one preset is active per context; every context in the stack receives every event until priorities come; the Input
layer handles no event; focus loss releases everything. Phase A's slice 10: RunicDocs says "GLFW key code plus
scancode"; the window is SDL3, so the place is SDL's scancode and the letter SDL's key code.

Decisions taken in CLI-1 that await the owner (also in the slice brief): a frame's origin is the camera's eye; the
draw distance is the lens's far plane; an entity's `RenderInstanceId` is a component (`RenderIdentity`) its maker
fills, until replication gives every entity a `GlobalEntityId`; the camera's up is +Y, and -Z when it looks straight
down.

## Future extensions

- Extractors on the worker pool, into per-worker arenas merged in a fixed order.
- Change-driven extractors (`ExtractRate::OnChange` in RunicDocs) for slow sources: fields, water, environment.
- A per-kind cap and frustum culling in each extractor, beyond the distance cull.
- Camera controls from input and a smoothed follow.
- Context priorities and consumption (a menu's bindings blocking the walk's), rebinding saved per player, axes from
  gamepads and the mouse, the standard interactions (hold, tap, N taps; CLI-10).
