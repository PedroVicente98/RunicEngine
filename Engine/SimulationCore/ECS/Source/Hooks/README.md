# Runic::ECS › Source/Hooks

Component lifecycle hooks behind the Runic API (on add, on remove) for the systems that keep something per entity, and the exit of a Relation whose target is destroyed.

- **Filled by:** ECS-4 (slice 11c)
- **Status:** empty until ECS-4 (slice 11c) starts

Private to `Runic::ECS`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::ECS` (or `Runic::ECS::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
