# Runic::Importer — module contract

Group: Tools · Headless: **tool** (built with the tools, never shipped to players) · Target: `Runic::Importer`
(`runic_importer`) · Packages: IMP-1, IMP-3, IMP-2

Source: RunicDocs › Architecture › World authoring and cooking (Engine, Game) (Interchange: glTF and terrain sources;
Cooker: the pipeline table; Markers and what they cook into: how collision is marked); Standalone runtime and editor
(Asset import); Godot-derived code (the Importer's Image); Scenes, prefabs and the project file (.runicmeta);
Repositories, build targets and processes (Engine modules: "glTF, images, fonts and audio into runtime data; a
.runicmeta per asset"); Modules, work packages and the implementation contract (IMP-1, IMP-3); Godot port map (slice
14a). Status: **IMP-1 implemented** (Phase A, slice 12), with its acceptance tests; **IMP-3 implemented** (Phase B,
slice 14a): the Godot-derived code on Godot 4.8-stable (6b1d992). The folder map is [README.md](README.md).

## Purpose

Blender and image editors make assets; the Importer brings them into the project's `Build/Cache`, where the Cooker
reads them: glTF is a source format read once, here, and never by the Cooker or a runtime. IMP-1 imports glTF and GLB
meshes with their collision sources, and PNG and JPEG images into GPU-compressed textures, through Godot's Image code.
Each asset keeps its stable AssetId, its content name and its import settings in a `.runicmeta` beside it.

## Public API

Namespace `Runic::Importer`. Headers are included by their path under `Public/`. No library types.

| Header | Holds | Since |
| --- | --- | --- |
| `Image.hpp` | `ImageFormat` (Godot 4.8's 49 formats, in its order), `UsedChannels`, `CompressMode`, `CompressSource`, `CompressProfile` (IMP-3; was `AstcFormat`), `Interpolation` (IMP-3); `ImageFormatName`, `FormatPixelSize`, `FormatBlockSize`, `FormatPixelsShifted` (IMP-3), `IsFormatCompressed`, `RequiredMipmaps`, `ImageDataSize`; `MipmapLevel`; `Image` (`Create`, `FromData`, the size, format and levels, `Convert`, `GenerateMipmaps` (with the alpha-test coverage since IMP-3), `Normalize`, `Resize`, `ResizeToPo2`, `IsSizePo2` (IMP-3), `DetectAlpha`, `DetectUsedChannels`, `SrgbToLinear`, `FixAlphaEdges`, `NormalMapToXy`, `Compress`, `CompressFromChannels`, `PixelAt`, `SetPixel`) | IMP-1, IMP-3 |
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
for one or two channels) or BPTC (BC7) when high quality is asked; on `Mobile` ETC2 or ASTC when high quality is asked
(ASTC's block from the automatic profile, Godot 4.8's default: 4x4 for colour, 6x6 for two channels, 8x8 for one);
a normal map in two channels (RGTC or EAC). A first level that is not whole blocks is resized up to them first
(nearest), as Godot 4.8's compressors do. `Lossless` keeps the pixels as they are.

## Owns

- The `.runicmeta` format and its defaults; the cache's `.runicimport` and `.runictexture` formats.
- Godot's Image code, the part an import needs (and its resize), and the calls into the compressors and decoders.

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

- `Source/Images/`: `Image.cpp` (Godot's core/io/image.cpp, the part ported), `ImageResize.cpp` (its resize and
  scalers, IMP-3), `ImageCompress.cpp` (Godot's etcpak, cvtt and astcenc modules' calls), `ImageLoaders.cpp` (Godot's
  PNG driver and JPEG loader).
- `Source/Gltf/`: `GltfImport.cpp` (fastgltf, the suffixes, meshoptimizer).
- `Source/Meta/`: `RunicMeta.cpp` (the `.runicmeta`, JSON through yyjson).
- `Source/Cache/`: `ImportedAssets.cpp` (the cache's file formats), `Importer.cpp` (the import rule, `ImportCache`).

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| IMP-1 | Runic::Importer: glTF through fastgltf and meshoptimizer into meshes and collision sources, images through Godot's Image code into GPU-compressed textures, the AssetId and import settings in a .runicmeta per asset; collision presets per file and Godot's naming suffixes (-col, -colonly, -convcolonly; -rcol stays an alias) | A Blender mesh imports into Build/Cache and cooks into walkable collision; importing again with the same settings changes nothing | **Implemented** (Phase A, slice 12): `RunicImporterTests` passes with the tests below; `runic-cook` imports the test project |
| IMP-3 | The Importer on Godot 4.8: the 4.7.2 to 4.8 changes of the Image code and the other files in its origin table | The Importer's tests pass; every derived file names 4.8-stable (6b1d992); importing the test project again reports what changed | **Implemented** (Phase B, slice 14a): `RunicImporterTests` passes, 38 tests; see "The 4.7.2 to 4.8 changes (IMP-3)" |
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

## Future extensions

- Images inside a glTF, materials, and the textures they name.
- Godot's other image formats (EXR, WebP, KTX, DDS, BMP, TGA, SVG) and its other Image operations (crop, blit, rotate,
  the roughness mipmaps, decompression).
- Skinned meshes, skeletons and clips (slice 23); fonts and audio (IMP-2); LODs.
- Importing in the editor's background with progress (EDT-22's asset browser).
