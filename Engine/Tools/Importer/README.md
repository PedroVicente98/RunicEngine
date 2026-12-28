# Runic::Importer

Tools · Headless: tool (never shipped to players) · Packages: IMP-1, IMP-3, IMP-4, IMP-2 · Status: IMP-1 implemented
(Phase A, slice 12), IMP-3 implemented (Phase B, slice 14a: on Godot 4.8), IMP-4 implemented (Phase B, slice 14b: LODs
and shadow meshes); contract in [ARCHITECTURE.md](ARCHITECTURE.md)

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): glTF, images, fonts and audio into
runtime data; a .runicmeta per asset

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Core, Content, Assets; privately fastgltf,
meshoptimizer, libpng, libjpeg-turbo, etcpak, ConvectionKernels, astc-encoder and yyjson

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | The module's API: the only headers other modules may include, by their path under `Public/`. No library types. | every package that adds API |
| [`Source/Images/`](Source/Images/README.md) | Godot's Image code (the part an import needs, and its resize), its calls into the GPU-format compressors, and its PNG and JPEG loaders. | IMP-1 (slice 12), IMP-3 (slice 14a) |
| [`Source/Gltf/`](Source/Gltf/README.md) | glTF and GLB through fastgltf: the nodes, Godot's naming suffixes, meshoptimizer; Godot's ImporterMesh steps (LODs, shadow meshes, vertex order). | IMP-1 (slice 12), IMP-4 (slice 14b) |
| [`Source/Meta/`](Source/Meta/README.md) | The .runicmeta, JSON through yyjson. | IMP-1 (slice 12) |
| [`Source/Cache/`](Source/Cache/README.md) | The cache's file formats, the import rule and the cache's index. | IMP-1 (slice 12) |
| `Tests/` | GoogleTest tests, registered with CTest; `Tests/Data/` holds the test region and images, and the script that writes them; [`Tests/References/`](Tests/References/README.md) holds what Godot 4.8 made, with what made it. | every package; References: IMP-4 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | exists (IMP-1 contract) |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call. | IMP-1 |

### Planned folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Source/Fonts/`, `Source/Audio/` | Fonts and audio import. | IMP-2 |

## Origin

Every derived file carries Godot's MIT header and a line naming its origin. Godot 4.8-stable (6b1d992):

| Runic file | Godot file |
| --- | --- |
| `Public/Image.hpp` | `core/io/image.h` |
| `Public/ImporterMesh.hpp` | `scene/resources/3d/importer_mesh.h` (and `LodsAsStored`, `servers/rendering/rendering_server.cpp`) |
| `Source/Images/Image.cpp`, `ImageResize.cpp` | `core/io/image.cpp` |
| `Source/Images/ImageCompress.cpp` | `modules/etcpak/image_compress_etcpak.cpp`, `modules/cvtt/image_compress_cvtt.cpp`, `modules/astcenc/image_compress_astcenc.cpp` |
| `Source/Images/ImageLoaders.cpp` | `drivers/png/png_driver_common.cpp`, `modules/jpg/image_loader_libjpeg_turbo.cpp` |
| `Source/Gltf/GltfImport.cpp` | `editor/import/3d/resource_importer_scene.cpp` (the naming suffixes, `_generate_meshes`' steps), `modules/gltf/gltf_document.cpp` (unused vertices dropped) |
| `Source/Gltf/ImporterMesh.cpp` | `scene/resources/3d/importer_mesh.cpp` (and `LodsAsStored`, `servers/rendering/rendering_server.cpp`) |

`Source/Cache/Importer.cpp` follows the steps of Godot's texture import (`editor/import/resource_importer_texture.cpp`)
without copying its code. What changed from 4.7.2: [ARCHITECTURE.md](ARCHITECTURE.md#the-472-to-48-changes-imp-3).
