# Runic::Network › Source/DiagnosticsLayer

The Diagnostics layer: network and replication metrics into the Core registry, and the RunicEditor attach channel (development and staging builds only).

- **Filled by:** NET-7 (slice 13), NET-11 (slice 39)
- **Status:** empty until NET-7 (slice 13) starts

Private to `Runic::Network`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Network` (or `Runic::Network::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
