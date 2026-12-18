# Runic::Cooker › Source/Inputs

What the Cooker reads: the assets the Importer left in Build/Cache and the placements of a project's `.runicscene` files (the Cooker has no second glTF importer).

- **Filled by:** COOK-1 (slice 12)
- **Status:** COOK-1 (slice 12) wrote `InputChecks.hpp`/`.cpp`: every problem in what is read, named by scene or asset source and entity; the input types are `Public/CookInput.hpp`. Slice 12 added `ProjectInput.cpp`: a `.runicscene`'s placements and the Importer's assets into a `CookScene` (`Public/ProjectInput.hpp`)

Private to `Runic::Cooker`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Cooker` (or `Runic::Cooker::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
