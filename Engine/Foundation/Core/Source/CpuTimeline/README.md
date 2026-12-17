# Runic::Core › Source/CpuTimeline

The CPU timeline: zones from `RUNIC_ZONE` recorded per thread and per frame, and sent to Tracy for detailed captures; development builds only (a shipping build compiles the macro to nothing and links no Tracy).

- **Filled by:** DEV-4 (Phase A, slice 6), as its interface change in Core
- **Status:** DEV-4 has `CpuTimeline.cpp` (the per-thread buffers, `EndFrame`, the zone) and `TracyBridge.hpp/.cpp` (`Runic::Core::Detail`: Tracy behind plain functions; the one file that includes Tracy) behind `Public/CpuTimeline.hpp`

Private to `Runic::Core`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Core` (or `Runic::Core::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
