# Simulation core

The authoritative simulation: Flecs behind the Runic API, 64-bit world space and the spatial partition, Jolt physics in double precision, and the multi-rate SimulationRuntime that owns the tick. Every module here is headless.

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| [Simulation](Simulation/README.md) | `Runic::Simulation` | SIM-1 (slice 6) | yes |
| [ECS](ECS/README.md) | `Runic::ECS` (and the opt-in `Runic::ECSNative`) | ECS-1 (slice 7) | yes |
| [Spatial](Spatial/README.md) | `Runic::Spatial` (the former Runic::World, renamed in slice 0) | WORLD-1 (slice 7) | yes |
| [Physics](Physics/README.md) | `Runic::Physics` | PHYS-1 (slice 10) | yes |
| [Scene](Scene/README.md) | `Runic::Scene` | SCENE-1 (slice 9) | yes |

Planned: Streaming (`Runic::Streaming`, STREAM-1, slice 24).

A group is a folder (and at most an umbrella target): it has no code of its own. Every module lives at
`Engine/SimulationCore/<Module>/` with the same shape; see [the Engine README](../README.md).
