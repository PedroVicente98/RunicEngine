# Runic::Spatial › Source/Partition

The world registry (what each WorldId is: one seamless world with its coordinate space, origin and partition; instances are InstanceIds of a world), Regions, Sectors and sparse 3D Cell keys. The partition is stable; which simulation owns what is decided elsewhere.

- **Filled by:** WORLD-1 (slice 7)
- **Status:** WORLD-1 (slice 7) wrote `WorldRegistry.cpp` (what each WorldId is), `CoordinateSpace.cpp` (cells and sectors of a world) and `WorldComponents.cpp` (the `WorldTransform` and `Region` components and their registration)

Private to `Runic::Spatial`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Spatial` (or `Runic::Spatial::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
