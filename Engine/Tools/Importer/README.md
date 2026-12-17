# Runic::Importer

Tools · Headless: tool (never shipped to players) · Packages: IMP-1, IMP-2 · Status: IMP-1 implemented (Phase A, slice
12); contract in [ARCHITECTURE.md](ARCHITECTURE.md)

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): glTF, images, fonts and audio into
runtime data; a .runicmeta per asset

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Core, Content, Assets; privately fastgltf,
meshoptimizer, libpng, libjpeg-turbo, etcpak, ConvectionKernels, astc-encoder and yyjson

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | The module's API: the only headers other modules may include, by their path under `Public/`. No library types. | every package that adds API |
| [`Source/Images/`](Source/Images/README.md) | Godot's Image code (the part an import needs), its calls into the GPU-format compressors, and its PNG and JPEG loaders. | IMP-1 (slice 12) |
| [`Source/Gltf/`](Source/Gltf/README.md) | glTF and GLB through fastgltf: the nodes, Godot's naming suffixes, meshoptimizer. | IMP-1 (slice 12) |
| [`Source/Meta/`](Source/Meta/README.md) | The .runicmeta, JSON through yyjson. | IMP-1 (slice 12) |
| [`Source/Cache/`](Source/Cache/README.md) | The cache's file formats, the import rule and the cache's index. | IMP-1 (slice 12) |
| `Tests/` | GoogleTest tests, registered with CTest; `Tests/Data/` holds the test region and images, and the script that writes them. | every package |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | exists (IMP-1 contract) |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call. | IMP-1 |

### Planned folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Source/Fonts/`, `Source/Audio/` | Fonts and audio import. | IMP-2 |
