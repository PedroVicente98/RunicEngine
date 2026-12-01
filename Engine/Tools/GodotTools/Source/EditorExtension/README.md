# Runic::GodotTools › Source/EditorExtension

The editor extension interface: the narrow, versioned C interface that project editor libraries (the game's, the Engine test project's) use instead of linking Engine libraries, shipped as the header-only Runic::EditorExtension target with a thin C++ wrapper.

- **Filled by:** GDT-20 (slice 20)
- **Status:** empty until GDT-20 (slice 20) starts

Private to `Runic::GodotTools`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::GodotTools` (or `Runic::GodotTools::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
