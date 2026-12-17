# Runic::Scene — module contract

Group: Simulation core · Headless: **yes** · Target: `Runic::Scene` (`runic_scene`) · Packages: SCENE-1

Source: RunicDocs › Architecture › Scenes, prefabs and the project file (Engine); Repositories, build targets and
processes (Engine modules: ".runicscene and .runicprefab files, the section registry, instantiation into an ECS world,
stable IDs"); Modules, work packages and the implementation contract (SCENE-1); Decisions log › Phase A order (17
December 2026). Status: **SCENE-1 implemented** (Phase A, slice 9). The folder map is [README.md](README.md).

## Purpose

A scene is the text file the editor and the tests read: a world, a region, a prefab, a test or a menu. Runic::Scene
reads and writes it, keeps a registry of the sections other modules own, puts a scene's entities into an ECS world
and writes a world back. The shipped game reads no text scene: the Cooker turns scenes into binary cells and prefabs
(from slice 12).

## Public API

Namespace `Runic::Scene`. No library types.

| Header | Holds |
| --- | --- |
| `SceneValue.hpp` | `SceneValue` (bool, integer, number, text, list, object with fields in order; `Float` for a float written in its shortest form), `WriteValue` (canonical text in Flecs Script's value syntax) and `ParseValue` (with the position where text stops being a value); typed reads that name the field (`x: is text, not a number`, `y: missing`). |
| `SceneFile.hpp` | The format: `kSceneMagic` "runic-scene", `kSceneFormat` 1, the extensions, `kEntitiesSection`, `kNextIdKey`; `SceneDocument` (header, next stable ID, entities, sections in file order), `SceneEntityRecord`, `SceneComponentRecord`, `SceneSection`, `SceneProblem` (with a `Content::ContentSource`); `ParseScene` and `WriteScene`. |
| `SceneCodecs.hpp` | `SceneComponentCodecs`: each component's save and load functions under its ECS name (`Add<T>`). |
| `SceneSections.hpp` | `SceneSectionHandler` (name, syntax, read, write) and `SceneSectionRegistry`. |
| `Scene.hpp` | `SceneEntity` (stable ID, name; the component `engine:scene_entity`), `RegisterSceneComponents`, `InstantiateScene`, `CaptureScene`. |

## The file

```text
runic-scene 1
kind = "region"
next_id = 3

=== entities (flecs) ===
@id 1
harbor_gate {
  engine.world_transform: {position: [1204.5, 12, -380.25]}
}

=== environment (json) ===
{ "fog": "env:harbor_fog" }
```

- The first line names the format and its version; a newer version is refused. Header lines are `key = value` (the
  value kept as written) until the first section; `next_id` is Scene's: the next stable ID to give.
- A section runs from its `=== name (syntax) ===` line to the next one. Its text is kept byte for byte.
- The entities section is Flecs Script's shape: `@id N` (the stable ID), then `name { ... }` with one component per
  line, written by its content ID with `.` for `:` and `/` (`engine.world_transform` is `engine:world_transform`),
  then the value. Entities are written in stable-ID order, components in name order, a blank line after each entity.
- Writing is canonical: a canonical file read and written again is the same bytes.

## Decisions taken in SCENE-1

1. **Components are converted by codecs** the owning module or the program registers, until ECS-3 describes component
   fields (owner, 17 December 2026). Scene's catalog row allows Core, Content and ECS only, so Spatial's
   `WorldTransform` is registered by whoever composes them (the RunicEditor today).
2. **The entities section is read by Scene's own reader**, in Flecs Script's syntax for entities and values, not by
   Flecs' parser: that needs Flecs' reflection of every component, which arrives with ECS-3 through Runic::ECS. The
   files stay the same when it changes.
3. **The stable ID** is a 64-bit number in `@id`, kept in the `SceneEntity` component with the name; `next_id` in the
   header means a deleted entity's ID is never given again. An entity captured without one gets the next ID and the
   name `entity_<id>`.
4. **Problems never stop a read**: a duplicate stable ID or name skips the second entity, a malformed component ID,
   a value that does not parse or one its codec refuses skips that component, an unclosed entity is dropped; each is
   reported once with `file:line`. Only text that is no scene, or a newer format, fails.
5. **Numbers keep their exact value**: integers in full, doubles and floats in their shortest round-trip form, so the
   copy simulates exactly as the original.

## Owns

The scene format, its reader and writer, the section registry, `SceneEntity`, instantiation and capture.

## Does not own

Any other module's component or section (they register codecs and handlers); scene instances with overrides,
ServerOnly and ClientOnly tags, script parameters, versions with migrations and the streaming policy, each wired when
its consumer arrives (RunicDocs); prefabs' inheritance (IsA) with the first prefab consumer; the binary cooked forms
(the Cooker, slice 12).

## Allowed dependencies

Core (`Result`), Content (`ContentId` for component names, `ContentSource` for problems), ECS (the world). PUBLIC, as
the headers use their types. No third party.

## Forbidden dependencies

Presentation, editor code, any library: the module is headless.

## Threading and tick model

Reading and writing a scene are plain functions on the caller's thread. Instantiation and capture change or read the
world, so they run where the world may change: on the simulation's thread outside a phase (the editor between ticks,
a test, a loader at a TickBoundary).

## Data ownership

`SceneDocument` is plain data the caller owns. The world owns the entities and their `SceneEntity`.

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| SCENE-1 | Runic::Scene: the .runicscene and .runicprefab format with sections, the section registry, instantiation into an ECS world and validation; stable IDs per entity, scene instances with overrides, ServerOnly and ClientOnly tags, script parameters, versions with migrations and a streaming policy, each wired when its consumer arrives | Loading and saving returns the same file; simulating from the copy gives the same result as from the original; an unknown section survives a save | **Implemented** (Phase A, slice 9): `RunicSceneTests` (`SceneValue.*`, `Scene.*`, 11 tests); the RunicEditor opens and saves its local world as a scene |

## Future extensions

- ECS-3: codecs from component field descriptions, and Flecs' own script parser behind Runic::ECS.
- The SCENE-1 items that wait for their consumers (above).
