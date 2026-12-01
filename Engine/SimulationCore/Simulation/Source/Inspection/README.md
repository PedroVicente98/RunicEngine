# Runic::Simulation › Source/Inspection

The simulation's inspection providers, registered in Core's registry: the world summary, entities with their components and states, queries, command queues, physics bodies and the server-view geometry (the models GodotTools holds until SIM-10).

- **Filled by:** SIM-10 (slice 11b)
- **Status:** empty until SIM-10 (slice 11b) starts

Private to `Runic::Simulation`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Simulation` (or `Runic::Simulation::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
