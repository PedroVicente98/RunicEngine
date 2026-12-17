# Runic::Importer — module contract

Group: Tools · Headless: **tool** (built with the tools, never shipped to players) · Target: `Runic::Importer`
(`runic_importer`) · Packages: IMP-1, IMP-2

Source: RunicDocs › Architecture › World authoring and cooking (Engine, Game) (Interchange: glTF and terrain sources;
Cooker: the pipeline table; Markers and what they cook into: how collision is marked); Standalone runtime and editor
(Asset import); Godot-derived code (the Importer's Image); Scenes, prefabs and the project file (.runicmeta);
Repositories, build targets and processes (Engine modules: "glTF, images, fonts and audio into runtime data; a
.runicmeta per asset"); Modules, work packages and the implementation contract (IMP-1). Status: **IMP-1 implemented**
(Phase A, slice 12), with its acceptance tests. The folder map is [README.md](README.md).

## Purpose

Blender and image editors make assets; the Importer brings them into the project's `Build/Cache`, where the Cooker
reads them: glTF is a source format read once, here, and never by the Cooker or a runtime. IMP-1 imports glTF and GLB
meshes with their collision sources, and PNG and JPEG images into GPU-compressed textures, through Godot's Image code.
Each asset keeps its stable AssetId, its content name and its import settings in a `.runicmeta` beside it.

## Public API

Namespace `Runic::Importer`. Headers are included by their path under `Public/`. No library types.

| Header | Holds | Since |
| --- | --- | --- |
| `Image.hpp` | `ImageFormat` (Godot's 47 formats, in its order), `UsedChannels`, `CompressMode`, `CompressSource`, `AstcFormat`; `ImageFormatName`, `FormatPixelSize`, `FormatBlockSize`, `IsFormatCompressed`, `RequiredMipmaps`, `ImageDataSize`; `MipmapLevel`; `Image` (`Create`, `FromData`, the size, format and levels, `Convert`, `GenerateMipmaps`, `Normalize`, `DetectAlpha`, `DetectUsedChannels`, `SrgbToLinear`, `FixAlphaEdges`, `NormalMapToXy`, `Compress`, `CompressFromChannels`, `PixelAt`, `SetPixel`) | IMP-1 |
| `ImageLoaders.hpp` | `LoadPng`, `LoadJpeg` (bytes into an `Image`, as Godot's loaders read them), `LoadImageFile` (by extension) | IMP-1 |
| `RunicMeta.hpp` | `AssetSourceKind` (`Mesh`, `Texture`), `CollisionPreset` (`None`, `VisualMesh`, `ConvexHull`, `SimplifiedMesh`), `TextureCompression` (`Lossless`, `GpuCompressed`), `TexturePlatform` (`Desktop`, `Mobile`), `MeshImportSettings`, `TextureImportSettings`, `RunicMeta`; `ReadRunicMeta`, `WriteRunicMeta`, `kRunicMetaExtension` | IMP-1 |
| `ImportedAssets.hpp` | `ImportedMesh` (positions, normals, uvs, indices), `CollisionMeshKind` (`Triangles`, `Convex`, `Simplified`), `ImportedCollisionMesh`, `ImportedAsset` (the id, name, source, the visual surfaces and their nodes in the asset's own space, and the collision meshes, each `Triangles`, `Convex` or `Simplified`, from the suffixes or the preset), `ImportedTexture`; `WriteImportedAsset`/`ReadImportedAsset`, `WriteImportedTexture`/`ReadImportedTexture`, `PeekImportStamp` | IMP-1 |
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
node's geometry is put in the asset's space (positions by the node's matrix, normals by its inverse transpose, the
winding reversed when the matrix mirrors), welded and put in vertex-cache order by meshoptimizer. A node's name says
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
for one or two channels) or BPTC (BC7) when high quality is asked; on `Mobile` ETC2 or ASTC when high quality is asked;
a normal map in two channels (RGTC or EAC). `Lossless` keeps the pixels as they are.

## Owns

- The `.runicmeta` format and its defaults; the cache's `.runicimport` and `.runictexture` formats.
- Godot's Image code, the part an import needs, and the calls into the compressors and decoders.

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

- `Source/Images/`: `Image.cpp` (Godot's core/io/image.cpp, the part ported), `ImageCompress.cpp` (Godot's etcpak,
  cvtt and astcenc modules' calls), `ImageLoaders.cpp` (Godot's PNG driver and JPEG loader).
- `Source/Gltf/`: `GltfImport.cpp` (fastgltf, the suffixes, meshoptimizer).
- `Source/Meta/`: `RunicMeta.cpp` (the `.runicmeta`, JSON through yyjson).
- `Source/Cache/`: `ImportedAssets.cpp` (the cache's file formats), `Importer.cpp` (the import rule, `ImportCache`).

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| IMP-1 | Runic::Importer: glTF through fastgltf and meshoptimizer into meshes and collision sources, images through Godot's Image code into GPU-compressed textures, the AssetId and import settings in a .runicmeta per asset; collision presets per file and Godot's naming suffixes (-col, -colonly, -convcolonly; -rcol stays an alias) | A Blender mesh imports into Build/Cache and cooks into walkable collision; importing again with the same settings changes nothing | **Implemented** (Phase A, slice 12): `RunicImporterTests` passes with the tests below; `runic-cook` imports the test project |
| IMP-2 | Fonts and audio import | — | Not started |

IMP-1's acceptance tests (`RunicImporterTests`, 31): `Image.*` (the format table: sizes, blocks and levels as Godot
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
does not); ConvectionKernels' rows run one after another (Godot spreads them over its worker pool); ASTC of an image
whose sides are not whole blocks fails with the size (Godot resizes it first; `Image::resize` is not ported yet); the
half-float and RGBE9995 conversions Godot takes from its Math and Color are written here; Godot's glTF import turns
`.`, `:`, `@`, `/`, `"` and `%` in node names into `_` before the suffixes are read, and so does this one.

## Future extensions

- Images inside a glTF, materials, and the textures they name.
- Godot's other image formats (EXR, WebP, KTX, DDS, BMP, TGA, SVG) and its other Image operations (resize, crop, blit).
- Skinned meshes, skeletons and clips (slice 23); fonts and audio (IMP-2); LODs.
- Importing in the editor's background with progress (EDT-22's asset browser).
