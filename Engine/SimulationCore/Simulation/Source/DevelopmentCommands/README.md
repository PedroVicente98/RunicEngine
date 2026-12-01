# Runic::Simulation › Source/DevelopmentCommands

The development command queue: commands that set a component field by name or set, toggle, clear, give a value to or retarget a state, applied in the Commands phase; compiled only into development builds, each write logged.

- **Filled by:** SIM-9 (slice 11b)
- **Status:** empty until SIM-9 (slice 11b) starts

Private to `Runic::Simulation`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Simulation` (or `Runic::Simulation::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
