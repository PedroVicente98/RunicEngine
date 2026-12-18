# Runic::Client › Source/Extraction

The extractor registry and the Engine extractors: entities as debug shapes first, then mesh instances, skinned instances, world anchors, lights, environment and volumes, water surfaces and field grids.

- **Filled by:** CLI-1 (slice 8), CLI-4 (slice 47), CLI-5 (slice 32), CLI-6 (slice 29), CLI-7 (slice 50), CLI-8 (slice 73)
- **Status:** CLI-1 (slice 8) wrote `ExtractorRegistry.cpp` (the registry) and `DebugShapeExtractor.cpp` (entities as debug shapes, and the registration of `DebugShape` and `RenderIdentity`)

Private to `Runic::Client`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Client` (or `Runic::Client::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
