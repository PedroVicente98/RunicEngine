# Runic::Cooker — module contract

Group: Tools · Headless: **tool** (built with the tools, never shipped to players) · Target: `Runic::Cooker`
(`runic_cooker`) · Packages: COOK-1 to COOK-8

Source: RunicDocs › Architecture › World authoring and cooking (Engine, Game) (Ownership; Interchange; Cooker; How
collision is marked; Cooked world files and packages; Authoring work per roadmap slice: the first cooker proof); Tools
(Engine) › Cooker; Repositories, build targets and processes (Engine modules); Modules, work packages and the
implementation contract (COOK-1). Status: **COOK-1 implemented** (first built in slice 9 on the preview branch
`preview/slices-3-11` from Godot's imports; reworked in Phase A's slice 12 to read the Importer's output and a
`.runicscene`, mirrored placements included). The folder map is [README.md](README.md).

## Purpose

One authored truth, many runtime products. The Cooker turns what was authored in the RunicEditor into Runic's native
formats, which client and server load without ever understanding an editor scene: no scene survives cooking, and no
glTF is read twice: the Importer reads it once into `Build/Cache`, and the Cooker reads the Importer's output. It runs
in `runic-cook` (and later inside the RunicEditor, and on build machines). COOK-1 is the first proof: an imported
mesh's visual geometry and its collision, its placements in a test cell (one of them mirrored), a collider; a
character walks on the result, and RunicClient draws it.

## Public API

Namespace `Runic::Cooker`. Headers are included by their path under `Public/`. No library types.

| Header | Holds | Since |
| --- | --- | --- |
| `CookInput.hpp` | `CookScene` (name, source, 64-bit origin, assets, placements, colliders), `InputAsset` (AssetId, content name, source, surfaces, collision meshes), `InputMesh`, `InputCollisionMesh` (node, `CollisionKind`, mesh), `CollisionKind` (`Triangles`, `ConvexHull`, `Simplified`), `InputPlacement` (entity name, asset, pose, scale; a negative scale mirrors), `InputCollider` (name, a primitive `Assets::CollisionShape`) | COOK-1 |
| `Cooker.hpp` | `Cook(scenes, settings)`, `CookSettings` (the output folder, the weld tolerance), `CookReport` (succeeded, problems, warnings, counts, triangles in and out, welded vertices, dropped and simplified triangles, files written, seconds); `PlacementIdOf`, `CellIdOf`, `CollisionIdOf`; `kDefaultWeldToleranceM` (0.1 mm), `kMinTriangleAreaM2`, the folder names `Meshes`, `Collision`, `Cells` | COOK-1 |
| `ProjectInput.hpp` | `ReadCookScene` (a `.runicscene`'s placements and the assets they name from `Importer::ImportCache` into a `CookScene`), `InputAssetFrom` (an `Importer::ImportedAsset` into an `InputAsset`); `kRenderMeshComponent` (`engine:render_mesh`) and its fields, `kSceneOriginKey` | COOK-1 (slice 12) |

**The cook rule:** a cook checks everything it was handed first and reports every problem, each a sentence naming the
scene or the asset's source and the entity or the asset (`World/test_region.runicscene: node Stray places asset
000000000000dead, which is not among the scene's imported assets`); a wrong input cooks nothing and leaves the
previous cook as it was. What the Cooker cannot make yet is a warning, and the cook goes on without it (a convex
hull). A cook that can go builds every file in memory, then replaces the previous cook's `Meshes/`,
`Collision/`, `Cells/` and `catalog.txt` in the output folder, the catalog written last. Two cooks of the same input
write the same bytes.

**What each input becomes:**

- An asset: its mesh (`Meshes/<id>.rmesh`), its surfaces merged into one, normals kept, or computed area-weighted when
  any surface has none; its catalog name is its content name. Every imported asset cooks a mesh, placed or not.
- A placement of an asset with collision: the asset's collision for that scale (`Collision/<id>.rcol`), cooked once
  per asset and scale (scales equal to a thousandth share one, cooked at that thousandth), so a runtime never scales a
  shape. Its triangles: the asset's collision meshes as the Importer read them (its visual nodes by the file's preset,
  its suffixed nodes by their suffix): `Triangles` as they are, `Simplified` first simplified by meshoptimizer (to a
  quarter of the triangles, no surface moved by more than 1% of the mesh's size); then scaled (a negative scale
  mirrors, and each triangle is turned back to face out), welded to a 0.1 mm grid, cleaned of triangles with two corners welded or less than
  10⁻⁸ m² of area, cleared of unused vertices, then built into a Jolt mesh shape through Runic::Physics to prove Jolt
  takes them. Its name: `<asset>/collision`, or `<asset>/collision_<x>_<y>_<z>` in thousandths for another scale (a
  negative one written `m1000`). A `ConvexHull` mesh is left out with a warning (Physics has no convex shape); an
  asset whose only collision is convex has none yet.
- A scene: one cell around its origin (`Cells/<id>.rcell`, named `<scene>/cell_0_0_0`): each placement with its stable
  ID, mesh, collision and pose relative to the origin, each collider with its stable ID and shape.

**The IDs:** an asset's AssetId is the one in its `.runicmeta` (the Importer gives it once). What has none of its own
gets 64-bit FNV-1a of a text, never 0: a placement or a collider from its scene and entity name (the same rock, the same
ID, cook after cook, on server and client), a cell from its scene, a collision from its asset and scale.

## Owns

- Cook orchestration (COOK-1: full cooks; incremental cooking is COOK-8's), the cook's checks and report.
- Collision cooking: simplification (meshoptimizer), mirroring, welding, cleaning, Jolt's acceptance.
- Reading a project for a cook: a `.runicscene`'s placements (`engine:render_mesh` and `engine:world_transform`) and
  the assets they name from the Importer's cache.
- Later: validation of data-driven definitions (COOK-2), world cooking into regions, sectors, sparse 3D cells,
  volumes, spawn areas and packages (COOK-3), client packages (COOK-4), skinned meshes (COOK-5), navigation tiles
  (COOK-6), water fragments (COOK-7).

## Does not own

- Reading glTF and the collision presets and suffixes (Runic::Importer, IMP-1): the Cooker reads `ImportedAsset`s.
- Reading the scene format (Runic::Scene, SCENE-1): the Cooker reads its records through `ParseScene`.
- The formats and their writers (Runic::Assets, ASSET-1): the Cooker links them.
- Loading cooked data at runtime (Runic::Assets loads; turning a cell into bodies is WORLD-3's and COOK-3's, slice 45;
  the programs do it themselves).

## Allowed dependencies

Catalog row (ceiling): Core, Content, Assets, Spatial, Physics, Navigation, Water, Scripting, Scene, Importer; third
parties Jolt, Recast, meshoptimizer, Zstandard. COOK-1 links Runic::Core, Runic::Content, Runic::Assets and
Runic::Importer (public: their types are in the input, the report and `ProjectInput.hpp`), and privately Runic::Physics
(Jolt's check goes through it, so the Cooker includes no Jolt header), Runic::Scene (the scene's records),
Runic::Spatial (the world transform's name) and meshoptimizer (simplification). Recast and Zstandard wait for their
packages.

## Forbidden dependencies

Any shipped executable linking the Cooker; a second glTF reader (the Importer's output is the only source); the
Platform; game code.

## Threading and tick model

A cook runs on the caller's thread (runic-cook's, later the editor's or a build machine's) and never touches a
simulation. It is not reentrant into the same output folder.

## Data ownership

The cook owns its report and, while it runs, the files it builds; the output folder's cooked files are replaced by
each full cook. The input belongs to the caller.

## Integration points

- `runic-cook` imports a project's `Content/` into `Build/Cache` (Runic::Importer), reads every `World/*.runicscene`
  with `ReadCookScene` and calls `Cook` into `Build/Cooked`. The RunicEditor cooks the same way later.
- Client and server read the output with `Assets::AssetCache` (the catalog, then cells, then collisions).

## Where the code lives

- `Public/CookInput.hpp`, `Public/Cooker.hpp`, `Public/ProjectInput.hpp`.
- `Source/Orchestration/Cooker.cpp`; `Source/Inputs/InputChecks.hpp`/`.cpp`, `Source/Inputs/ProjectInput.cpp`;
  `Source/Collision/CollisionCooking.hpp`/`.cpp`.
- `Tests/CookerTests.cpp`: the tests link Runic::Physics to walk on what they cooked, and import the Importer's test
  region (`Engine/Tools/Importer/Tests/Data`).

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| COOK-1 | First cooker proof: geometry from the Importer's output (no second glTF importer) into Jolt collision and a cell visual list; a mirrored placement cooks its own collision | A Blender mesh renders through the Runic renderer and is walkable; a mirrored placement is walkable | **Implemented** (v4's slice 9, preview branch; reworked in Phase A's slice 12): `RunicCookerTests` passes with the 11 tests below; `runic-cook` cooks the test project and RunicClient `--cooked` draws it and walks on it |
| COOK-2 to COOK-8 | Validation of definitions, world cooking, client export, skinned meshes, navigation tiles, water, incremental cooking at scale | See RunicDocs | Not started |

COOK-1's acceptance tests (`RunicCookerTests`): `Cooker.*` (**a scene cooks into a mesh, a collision and a cell that
Runic::Assets reads back**, with the cell's 64-bit origin and the placement's stable ID; **a character walks on the
cooked collision 8,600 km out and stops at the collider**; collision meshes under the convention replace the visual
mesh; welding and degenerate triangles; a scaled placement gets its own collision and equal scales share one; IDs and
bytes stable from cook to cook; **a wrong scene cooks nothing and says what and where**: an unknown asset, a flat
scale, a position that is not finite, a collider without size, a second asset with the same ID, an asset without
triangles; **a mirrored placement gets its own collision, its triangles facing out, and is walkable**; a convex hull
is left out with a warning and the cook goes on; a simplified mesh cooks fewer triangles and is walkable),
`CookerProject.*` (**the Importer's test region, read from a `.runicscene` and the import cache, cooks and is
walkable, its mirrored copy too**; a placement naming no imported mesh is a problem naming the entity). "Renders
through the Runic renderer": RunicClient `--cooked` and its CTest.

Decisions taken in COOK-1 that await the owner: the Cooker reads the Importer's `ImportedAsset`s and a scene's
`engine:render_mesh` records (slice 12; CORE-4's RenderMesh is slice 29's, and WorldTransform has no scale, so the
scale is in the record); a convex hull is a warning, not a failure, until Physics has a convex shape;
simplification to a quarter of the triangles within 1% of the mesh's size; collision per asset and scale, scales sharing to a thousandth; welding to a
0.1 mm grid and dropping triangles under 10⁻⁸ m²; Jolt's acceptance through Physics; one cell per scene until COOK-3's
64 m cells; a full cook replaces the previous one and a wrong input writes nothing; IDs of placements, cells and
collisions from FNV-1a of their names; a mirrored (negative) scale cooks its own collision with its triangles turned
back.

Costs, measured (release, `-O2`): cooking a 130,050-triangle asset placed 100 times (its mesh, one collision welded,
cleaned and built by Jolt, the cell, the catalog) 108 ms.

## Future extensions

- COOK-3: regions, sectors, sparse 3D cells of 64 m, volumes, spawn areas, packages with Zstandard, client cell
  visual lists apart from server cells, collision near the player for client prediction.
- Convex hulls, when Physics has a convex shape.
- Per-node collision presets (the preset is per file today).
- Jolt's own binary shapes in the collision files, once Physics can read them.
- COOK-8: incremental cooking of only the cells an edit touches.
