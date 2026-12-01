# Runic::Simulation › Source/SpatialIndex

The runtime spatial index of entities, updated from their WorldTransform after movement on the worker pool, queried by targeting, hit detection, interest, perception and volume membership.

- **Filled by:** SIM-12 (slice 11d)
- **Status:** empty until SIM-12 (slice 11d) starts

Private to `Runic::Simulation`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Simulation` (or `Runic::Simulation::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
