# Runic::Streaming › Source/Requests

What to load and unload: a whole cooked folder (tests, the editor, the programs), later the requests of World's activation volumes.

- **Filled by:** STREAM-1 (slice 11c); STREAM-2 (slice 21)
- **Status:** empty until STREAM-1 (slice 11c) starts

Private to `Runic::Streaming`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Streaming` (or `Runic::Streaming::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
