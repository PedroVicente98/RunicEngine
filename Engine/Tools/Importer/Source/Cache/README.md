# Runic::Importer › Source/Cache

The cache's file formats (.runicimport, .runictexture), the import rule (stamps, the .runicmeta made once) and the cache's index.

- **Filled by:** IMP-1 (slice 12)
- **Status:** IMP-1 (slice 12) wrote `ImportedAssets.cpp`, `Importer.cpp` and `CacheFile.hpp` (the file header shared by both formats).

Private to `Runic::Importer`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Importer` (or `Runic::Importer::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
