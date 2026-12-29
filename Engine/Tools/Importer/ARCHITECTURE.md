# Runic::Importer — module contract

Group: Tools · Headless: **tool** (built with the tools, never shipped to players) · Target: `Runic::Importer`
(`runic_importer`) · Packages: IMP-1, IMP-3, IMP-4, IMP-2

Source: RunicDocs › Architecture › World authoring and cooking (Engine, Game) (Interchange: glTF and terrain sources;
Cooker: the pipeline table; Markers and what they cook into: how collision is marked); Standalone runtime and editor
(Asset import); Godot-derived code (the Importer's Image); Scenes, prefabs and the project file (.runicmeta);
Repositories, build targets and processes (Engine modules: "glTF, images, fonts and audio into runtime data; a
.runicmeta per asset"); Modules, work packages and the implementation contract (IMP-1, IMP-3, IMP-4); Godot port map
(slice 14a; slice 14b › IMP-4); Godot parity table (Mesh LODs and shadow meshes at import). Status: **IMP-1
implemented** (Phase A, slice 12), with its acceptance tests; **IMP-3 implemented** (Phase B, slice 14a): the
Godot-derived code on Godot 4.8-stable (6b1d992); **IMP-4 implemented** (Phase B, slice 14b): Godot 4.8's ImporterMesh
steps, LODs and shadow meshes, bit for bit with Godot's import. The folder map is [README.md](README.md).

## Purpose

Blender and image editors make assets; the Importer brings them into the project's `Build/Cache`, where the Cooker
reads them: glTF is a source format read once, here, and never by the Cooker or a runtime. IMP-1 imports glTF and GLB
meshes with their collision sources, and PNG and JPEG images into GPU-compressed textures, through Godot's Image code.
Each asset keeps its stable AssetId, its content name and its import settings in a `.runicmeta` beside it.

## Public API

Namespace `Runic::Importer`. Headers are included by their path under `Public/`. No library types.

| Header | Holds | Since |
| --- | --- | --- |
| `ImageCompressors.hpp` | `ImageCompressors()`: Godot's compress hooks as Core's `ImageCodecs` table (etcpak for S3TC, ETC and ETC2; ConvectionKernels for BPTC; astc-encoder for ASTC), which `Core::Image::Compress` takes (REN-6, D93). Godot's Image (`Image.hpp`: formats, levels, conversion, mipmaps, resize, detection, the import fixes, compression through the table) is `Runic::Core`'s since REN-6 (D91) | IMP-1, IMP-3, REN-6 |
| `ImageLoaders.hpp` | `LoadPng`, `LoadJpeg` (bytes into a `Core::Image`, as Godot's loaders read them), `LoadImageFile` (by extension) | IMP-1 |
| `RunicMeta.hpp` | `AssetSourceKind` (`Mesh`, `Texture`), `CollisionPreset` (`None`, `VisualMesh`, `ConvexHull`, `SimplifiedMesh`), `TextureCompression` (`Lossless`, `GpuCompressed`), `TexturePlatform` (`Desktop`, `Mobile`), `MeshImportSettings`, `TextureImportSettings`, `RunicMeta`; `ReadRunicMeta`, `WriteRunicMeta`, `kRunicMetaExtension` | IMP-1 |
| `ImporterMesh.hpp` | `MeshLod` (a distance and its indices), `MeshSurfaceArrays` (Godot's surface arrays), `ImporterSurface`, `BoneTransform`, `ImporterMesh` (`GenerateLods`, `CreateShadowMesh`, `OptimizeIndices`, `ShadowMesh`), `LodsAsStored`, `kDefaultLodNormalMergeAngle` | IMP-4 |
| `ImportedAssets.hpp` | `ImportedMesh` (positions, normals, uvs, indices, and since IMP-4 its `lods`), `CollisionMeshKind` (`Triangles`, `Convex`, `Simplified`), `ImportedCollisionMesh`, `ImportedAsset` (the id, name, source, the visual surfaces and their nodes in the asset's own space, their shadow surfaces (IMP-4), and the collision meshes, each `Triangles`, `Convex` or `Simplified`, from the suffixes or the preset), `ImportedTexture`; `WriteImportedAsset`/`ReadImportedAsset`, `WriteImportedTexture`/`ReadImportedTexture`, `PeekImportStamp` | IMP-1 |
| `Importer.hpp` | `ImportSpec` (the project's content folder, the cache folder, the namespace, where new AssetIds come from), `ImportOutcome` (`Imported`, `Unchanged`, `Failed`), `ImportedEntry`, `ImportReport`; `ImportFile`, `ImportFolder`; `ContentNameFromPath`, `IsImportable`; `ImportCache` (`Open`, `Entries`, `FindAsset`, `LoadAsset`, `LoadTexture` by AssetId or content name) | IMP-1 |

**The import rule:** a source with no `.runicmeta` gets one, with a new AssetId, its content name from its path
(`Content/TestRegion/test_region.glb` → `engine:test_region/test_region`) and the default settings; a source with one
keeps its ID and name, so a renamed or moved file keeps its identity when its `.runicmeta` moves with it. An import
writes one cache file per asset, `<AssetId>.runicimport` (a mesh) or `<AssetId>.runictexture`, whose header holds the
import's stamp: 64-bit FNV-1a of the importer's format version, the source's bytes and the `.runicmeta`'s text. An
import whose stamp equals the cache file's writes nothing and reports `Unchanged`: importing again with the same
settings changes nothing. Files are written to a temporary name and renamed. Two imports of the same input write the
same bytes.

**What a glTF becomes:** one asset. The default scene's nodes are walked with their transforms; every triangle mesh
node's geometry is put in the asset's space (positions by the node's matrix, normals by its inverse transpose and
normalized again when that turns them, the winding reversed when the matrix mirrors). A visual node's primitives then
go through Godot's scene import (IMP-4, "ImporterMesh" below): unused vertices dropped, nothing welded, LODs and a
shadow mesh generated, indices and vertices in meshoptimizer's cache and fetch order. Collision is welded and put in
vertex-cache order by meshoptimizer (IMP-1). A node's name says
what it is, as Godot reads it (trailing digits, spaces and `_` removed, so Blender's `.001` copies count; the suffix
after `-` or `_` at the end, or after `$` anywhere, any case):

| Suffix | The node's mesh is |
| --- | --- |
| none | visual, and collision by the file's `.runicmeta` preset (its triangles, its convex hull, its triangles for the Cooker to simplify, or none) |
| `-col` (`-rcol` is an alias) | visual, and triangle collision of itself |
| `-convcol` | visual, and convex collision of itself |
| `-colonly` | triangle collision only |
| `-convcolonly` | convex collision only |

The preset is the file's (RunicDocs: collision presets per file); per-node presets come later. Points, lines and
strips are reported and skipped; a primitive without positions too.

**What an image becomes:** an `ImportedTexture`. The source is decoded into RGBA8 (or RGB8, L8, LA8 as it is), its
alpha edges fixed, mipmaps made (2x2 averages, as Godot makes them; renormalized for a normal map), then for
`GpuCompressed` compressed as Godot's texture import does: on `Desktop` S3TC (DXT1 for no alpha, DXT5 for alpha, RGTC
for one or two channels) or BPTC (BC7) when high quality is asked; on `Mobile` ETC2 or ASTC when high quality is asked
(ASTC's block from the automatic profile, Godot 4.8's default: 4x4 for colour, 6x6 for two channels, 8x8 for one);
a normal map in two channels (RGTC or EAC). A first level that is not whole blocks is resized up to them first
(nearest), as Godot 4.8's compressors do. `Lossless` keeps the pixels as they are.

## Owns

- The `.runicmeta` format and its defaults; the cache's `.runicimport` and `.runictexture` formats.
- The calls into Godot's compressors (its etcpak, cvtt and astcenc modules) and its PNG and JPEG decoders. Godot's
  Image itself is Core's (REN-6, D91): the Importer reads and compresses images through it.

## Does not own

- Cooked formats and what runtimes load: Runic::Assets. Collision cooking and simplification for collision: the
  Cooker (it reads `ImportedAsset`s, RunicDocs: no second glTF importer).
- Drawing a texture: the Renderer takes RGBA8 today; GPU formats are a later Renderer change.
- Fonts and audio: IMP-2. Skinned meshes, skeletons and clips: slice 23. Materials: later.
- Where `Build/Cache` is: the project (`.runicproject`), passed in by the caller.

## Allowed dependencies

`Runic::Core`, `Runic::Content`, `Runic::Assets` (the catalog's row). Private: fastgltf (with simdjson and simdutf),
meshoptimizer, libpng (with zlib), libjpeg-turbo, etcpak, ConvectionKernels, astc-encoder, yyjson.

## Forbidden dependencies

Every module above Assets; the Renderer and any GPU code (Godot's betsy compressor needs a RenderingDevice, so the
CPU compressors stand in for it); Godot; RunicPlatform and RunicGame. Library types in a public header.

## Threading and tick model

Plain functions and one class over files, on the caller's thread. No simulation: the Importer runs in the RunicEditor
and `runic-cook`, never in a client or a server.

## Data ownership

An `Image`, an `ImportedAsset` and an `ImportedTexture` are values; the `ImportCache` holds the cache's index (the IDs
and names of its files) and reads a file each time it is asked.

## Integration points

- `runic-cook` imports a project's `Content/` into `Build/Cache` before it cooks (slice 12).
- The Cooker reads `ImportedAsset`s from the cache by the AssetIds a scene names (COOK-1).
- The RunicEditor imports in the background (later: the asset browser, EDT-22).

## Where the code lives

- `Source/Images/`: `ImageCompress.cpp` (Godot's etcpak, cvtt and astcenc modules' compressors, given to
  `Core::Image::Compress` as the codec table `ImageCompressors()` returns: Godot's modules set Image's static hooks,
  D93; since REN-6 the destination levels come from Godot's own `get_image_mipmap_offset_and_dimensions`, the same
  bytes), `ImageLoaders.cpp` (Godot's PNG driver and JPEG loader). `Image.cpp` and `ImageResize.cpp` (Godot's
  core/io/image.cpp, IMP-1 and IMP-3) moved to Core with REN-6 (`Engine/Foundation/Core/Source/Image/`, D91), and
  their tests with them (Core's `Tests/ImageTests.cpp`); the compression tests stay here (`Tests/ImageCompressTests.cpp`).
- `Source/Gltf/`: `GltfImport.cpp` (fastgltf, the suffixes, meshoptimizer), `ImporterMesh.cpp` (Godot's ImporterMesh
  steps, IMP-4).
- `Source/Meta/`: `RunicMeta.cpp` (the `.runicmeta`, JSON through yyjson).
- `Source/Cache/`: `ImportedAssets.cpp` (the cache's file formats), `Importer.cpp` (the import rule, `ImportCache`).

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| IMP-1 | Runic::Importer: glTF through fastgltf and meshoptimizer into meshes and collision sources, images through Godot's Image code into GPU-compressed textures, the AssetId and import settings in a .runicmeta per asset; collision presets per file and Godot's naming suffixes (-col, -colonly, -convcolonly; -rcol stays an alias) | A Blender mesh imports into Build/Cache and cooks into walkable collision; importing again with the same settings changes nothing | **Implemented** (Phase A, slice 12): `RunicImporterTests` passes with the tests below; `runic-cook` imports the test project |
| IMP-3 | The Importer on Godot 4.8: the 4.7.2 to 4.8 changes of the Image code and the other files in its origin table | The Importer's tests pass; every derived file names 4.8-stable (6b1d992); importing the test project again reports what changed | **Implemented** (Phase B, slice 14a): `RunicImporterTests` passes, 38 tests; see "The 4.7.2 to 4.8 changes (IMP-3)" |
| IMP-4 | Mesh LODs and shadow meshes at import, as Godot 4.8's ImporterMesh makes them with meshoptimizer | An imported test mesh gets the LOD levels and screen errors Godot 4.8 gives it, and the renderer picks among them | **Implemented** (Phase B, slice 14b): `RunicImporterTests` passes, 44 tests; the LODs are Godot's bit for bit; the renderer's choice among them is REN-6's (see "ImporterMesh (IMP-4)") |
| IMP-2 | Fonts and audio import | — | Not started |

IMP-1's acceptance tests (`RunicImporterTests`, 31; since REN-6 the `Image.*` cases that need no compressor run in Core's tests and the rest here as `ImageCompress.*`): `Image.*` (the format table: sizes, blocks and levels as Godot
computes them; wrong sizes and data refused; conversion; mipmaps; alpha and channel detection; alpha edges; sRGB and
linear; **compression to DXT1, DXT5, RGTC, BC7, ETC2, EAC and ASTC** with the size each format must have, different
pixels making different blocks; a compressed image refuses a second compression); `ImageLoaders.*` (a PNG and a JPEG
decode to their pixels; a broken file is an error); `RunicMeta.*` (a meta round-trips through its canonical text;
defaults; a wrong or unknown field is an error naming it); `ImportedAssets.*` (the cache formats round-trip; a
changed byte fails the checksum); `ImporterNames.*` (content names from paths; what is importable);
`ImporterProject.*` (**a folder imports, then imports again and changes nothing**; a changed setting re-imports only
that asset; **the test region imports** with its visual surfaces, its `-col`, `-colonly` and `-convcolonly` nodes, a
Blender `.001` copy, welded boxes and the guide's lines reported; **a mirrored node's winding turns**; the preset
decides the collision of nodes without a suffix; images become DXT1, DXT5, BC7 or ETC2 by their settings; the cache
finds by ID and name; a broken source fails alone).

Decisions taken in IMP-1 that await the owner: the pins (the newest releases on 17 December 2026, the owner's choice,
simdutf added because fastgltf needs it); the CPU compressors stand in for betsy; images inside a glTF are not imported
yet (a standalone image is); `-convcol` is accepted as Godot accepts it; the content name is snake case from the path.
Taken while writing the code: libjpeg-turbo is built through `ExternalProject_Add` (its CMake refuses
`add_subdirectory`, and says so); etcpak 2.1 needs its `bc7enc.cpp` linked (ProcessDxtc calls it; Godot's newer copy
does not); ConvectionKernels' rows run one after another (Godot spreads them over its worker pool); the
half-float and RGBE9995 conversions Godot takes from its Math and Color are written here; Godot's glTF import turns
`.`, `:`, `@`, `/`, `"` and `%` in node names into `_` before the suffixes are read, and so does this one.

## The 4.7.2 to 4.8 changes (IMP-3)

Slice 14a's rule (RunicDocs › Godot port map › Slice 14a): each file's diff is ported where Runic took the code it
touches; the rest is named here with the reason.

| Godot file | 4.8 change | Here |
| --- | --- | --- |
| `core/io/image.cpp`, `image.h` | `FORMAT_ASTC_6x6` and `FORMAT_ASTC_6x6_HDR` at the end of the formats; their name, size, block (6) and minimum size; `is_format_compressed` covers them | Ported (`ImageFormat::Astc6x6`, `Astc6x6Hdr`; 49 formats) |
| | `get_format_pixels_shifted` replaces `get_format_pixel_rshift` (6x6 packs 36 pixels in 16 bytes, 4/9) | Ported (`FormatPixelsShifted`; the level sizes use it) |
| | `CompressProfile` replaces `ASTCFormat` in `compress`, `compress_from_channels` and the ASTC compressor's signature | Ported (`CompressProfile`); `ASTCFormat` stays in Godot only for its bindings' compatibility, not taken |
| | `generate_mipmaps` keeps the alpha-test coverage: `_alpha_test_coverage`, `_scale_alpha_to_coverage`, `_scale_mipmap_alpha_bias` | Ported, Godot's cell indexing (by the cell row's width) kept as it is |
| | `srgb_to_linear` and `linear_to_srgb` on RGBH and RGBAH (`_srgb2lin_hf`, `_lin2srgb_hf`), on Godot's worker pool by rows | Ported; the rows run one after another, as the compressors' rows do |
| | `color_to_rgba4444` and `color_to_rgb565` round to the nearest step (`_quantize_unorm_fast`) | Ported |
| | `resize(…, INTERPOLATE_NEAREST)`, which 4.8's compressors call | `Image::resize`, `resize_to_po2` and their scalers ported whole (`ImageResize.cpp`): Phase A had none |
| | `validate_3d_image` accepts block-sized mipmaps; `get_format_component_mask` and `decompress` know 6x6 | Not taken: Runic has no 3D images, component masks or decompression yet (Future extensions) |
| | `get_data` returns a reference; `save_png_to_buffer` gains a fast flag; the bindings; parameter renames | Not taken: Godot's API and bindings (the Importer saves no PNG) |
| `drivers/png/png_driver_common.cpp` | `image_to_png` gains `PNG_IMAGE_FLAG_FAST` | Not taken: the Importer only reads PNG |
| `drivers/png/image_loader_png.cpp` | `RETURN_IF_ERROR` | Nothing to port (Godot's error macro) |
| `modules/jpg/image_loader_libjpeg_turbo.cpp` | Refuses more than `Image::MAX_PIXELS` | Ported (`Image::kMaxPixels`) |
| `modules/etcpak/image_compress_etcpak.cpp` | The first level resized (nearest) up to 4x4 blocks instead of keeping a side of 1 or 2; `CompressEtc1Rgb` and `CompressBc1` without dithering; `ETCPAK_COMPRESS_ENABLED` | Ported (etcpak 2.1, Runic's pin, has both); the define is Godot's build |
| `modules/cvtt/image_compress_cvtt.cpp` | The same resize; offsets by `get_format_pixels_shifted` | Ported |
| `modules/astcenc/image_compress_astcenc.cpp` | `_pick_profile_from_channels`; 4x4, 6x6 or 8x8 from the profile; the resize up to whole blocks; 6x6 decompression | Ported, but decompression (none in Runic yet) |
| `editor/import/3d/resource_importer_scene.cpp` | `-occ`, `-occonly` and `-navmesh` tested before the collision suffixes; `-rigid` names the mesh too; global script classes, mesh-library categories, lightmap caches, animation compression | The collision suffixes' order among themselves is unchanged; the rest is not taken: Runic imports none of those yet |
| `editor/import/resource_importer_texture.cpp` (no row of the port map; added) | `compress/high_quality_mode` (the profile) and `mipmaps/preserve_alpha_test_coverage`, `mipmaps/alpha_test_threshold` | The import uses the defaults (automatic profile, no coverage kept): the `.runicmeta` has no such settings yet (provisional, phase-b/README.md) |

Measured (`runic-cook` on the test project with the Importer's three test images, before and after): the cache's
format is 2, so every asset imports again; the mesh and the DXT5 texture (`leaf.png`) are the same bytes, and the two
DXT1 textures (`rock_albedo.png`, `stone.jpg`) change, as 4.8 no longer dithers BC1.

## ImporterMesh (IMP-4)

Godot 4.8's `scene/resources/3d/importer_mesh.cpp`, read whole. Its scene import (`_generate_meshes`) runs three of its
functions on every mesh, in this order, and those are ported one to one in `Source/Gltf/ImporterMesh.cpp`:

| Godot | Runic | What it does |
| --- | --- | --- |
| `generate_lods` | `ImporterMesh::GenerateLods` | Per triangle surface: vertices merged when they share a position and their normals are within the merge angle (20°, Godot's default) and their uvs, uv2s, tangent signs and colours agree; skinned vertices posed first; then `meshopt_simplifyWithAttributes` (normals, and colours when present, as attributes) asked for half the triangles again and again, with Godot's options (sparse, locked border, prune with one retry without it, regularize for deformable meshes), its cumulative error (×1.5 at least per level), its stops (a level keeping 75% or more, an error above 1) and its distance (`error × meshopt_simplifyScale`) |
| `create_shadow_mesh` | `ImporterMesh::CreateShadowMesh` | Per surface: positions alone, equal positions welded, the same LODs remapped; none for blend shapes, bones or weights |
| `optimize_indices` | `ImporterMesh::OptimizeIndices` | Per surface: the indices and every LOD in vertex-cache order, then the vertices in the order the LODs (coarsest first) and the indices use them, unused ones dropped, every array and blend shape remapped; the shadow mesh too |
| `get_mesh` (the LOD Dictionary) with `RenderingServer::mesh_create_surface_data_from_arrays` | `LodsAsStored` | What an ArrayMesh keeps of a surface's LODs: sorted by distance, a repeated distance keeping its last list, a level skipped when its distance is not above zero, it is empty or not smaller than the surface's indices |

The calls are meshoptimizer's own (Godot's `SurfaceTool` function pointers are set to them by
`modules/meshoptimizer`), version 1.3 on both sides. The arithmetic is Godot's: its `Vector3` dot, cross and
normalize, its doubles where it compares a float with `CMP_EPSILON2`, and the file is built without floating-point
contraction (`-ffp-contract=off`); with contraction the references still match (measured), so the flag only keeps it so.

**The rest of importer_mesh.cpp:** `merge_importer_meshes` serves the scene import's single-mesh save, which the
Importer does not have (Missing, with it); `convex_decompose` and `create_convex_shape`'s simplify path need V-HACD
(Missing, with a decomposition preset); `create_navigation_mesh` waits for navigation (COOK-6); `lightmap_unwrap_cached`
waits for the lightmapper (77+); `create_trimesh_shape`, `create_convex_shape` and `get_faces` build Godot's physics
shapes, which the Importer's collision meshes and the Cooker replace (IMP-1, COOK-1); `add_surface`, the getters and
setters, `get_mesh`, `from_mesh`, `_set_data`, `_get_data`, the blend-shape names and the bindings are Godot's Resource
API, which `ImporterMesh`'s members, `ImportedMesh` and the cache file stand for. The parity table's row says so.

**How a glTF reaches it.** Godot's glTF import hands ImporterMesh each primitive's arrays with unused vertices
dropped, nothing welded and the triangles clockwise; Runic's import does the same (`WithoutUnusedVertices`,
`GodotSurface`) and turns the result back to counter-clockwise, so the stored mesh is Godot's with Runic's winding.
Normals are left as the file has them unless the node's transform turns them, as Godot leaves them.

**Where it differs from Godot, and why:**

- Positions are in the asset's space (the node's transform applied, IMP-1), so a scaled node's LOD distances are in
  that space; Godot keeps the transform on the node and the renderer scales the distance.
- The glTF import reads no tangents, colours, second uvs, bones, weights or blend shapes yet, so those branches of
  `GenerateLods`, `CreateShadowMesh` and `OptimizeIndices` run only from their tests until skinned meshes come (COOK-5,
  slice 23); there is no skin pose (`_get_skinned_pose_transforms`) until then.
- The `.runicmeta` has no `generate_lods`, `create_shadow_meshes` or `normal_merge_angle` setting: Godot's defaults
  are used (on, on, 20°). Provisional; phase-b/README.md › Open items.
- Godot's `ERR_FAIL_*` returns become failed `Core::Result`s with its messages, leaving the mesh as Godot leaves it.
  Where Godot made normals per index and then read them per vertex, reading past its array when a surface has more
  vertices than indices, the port fails instead (it cannot happen through the glTF import, which drops unused vertices).
- The LODs are sorted with `std::stable_sort`; Godot's sort is an insertion sort up to 16 elements, so the same.

**The references** (`Tests/References/`, each with what made it): `Lods/` — eleven fixed meshes through Godot 4.8's
`ImporterMesh.generate_lods` (plain, coloured, without normals, mirrored tangents, hard edges at 20° and 100°,
islands, a blend shape, skinned with four and eight weights, posed and not); `LodPipeline/` — a glb imported by
Godot 4.8's editor (LODs and shadow meshes on, compression off), its ImporterMesh input and the imported ArrayMesh.

**Measured:** `GenerateLods` gives every reference case Godot's levels bit for bit (4 to 7 levels each); the three
steps on Godot's own input give its imported mesh exactly (vertices, indices, LODs, shadow mesh); Runic's import of the
glb gives the same (WobblySphere 4 levels, HardBox 3). Godot's stored normals differ from the ones it was given by up
to 1.1e-4 (its 16-bit axis-and-angle storage), so normals are compared exactly against the input and within 1/4096
against the stored ones.

**Done when, the renderer's half:** the renderer picking among the levels is RunicDocs' REN-6 (mesh LOD selection is
in `render_forward_clustered`, checkpoint 1, and checked in checkpoint 2), and cooked meshes reach it with REN-8 and
COOK-4. IMP-4's levels are the data that check uses. Provisional; phase-b/README.md › Open items.

## Future extensions

- Images inside a glTF, materials, and the textures they name.
- Godot's other image formats (EXR, WebP, KTX, DDS, BMP, TGA, SVG) and its other Image operations (crop, blit, rotate,
  the roughness mipmaps, decompression).
- Skinned meshes, skeletons and clips (slice 23), which also feed ImporterMesh their bones, weights and blend shapes;
  fonts and audio (IMP-2).
- The LOD and shadow-mesh import settings in the `.runicmeta`, per file and per mesh, as Godot's scene import has them.
- Importing in the editor's background with progress (EDT-22's asset browser).
