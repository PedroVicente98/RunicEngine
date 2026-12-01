# Simulation core

The authoritative simulation: Flecs behind the Runic API, 64-bit world space and the spatial partition, Jolt physics in double precision, the multi-rate SimulationRuntime that owns the tick, and the streaming that puts cooked cells into it. Every module here is headless.

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| [ECS](ECS/README.md) | `Runic::ECS` | ECS-1 (slice 4) | yes |
| [World](World/README.md) | `Runic::World` | WORLD-1 (slice 4) | yes |
| [Physics](Physics/README.md) | `Runic::Physics` | PHYS-1 (slice 7) | yes |
| [Simulation](Simulation/README.md) | `Runic::Simulation` | SIM-1 (slice 3) | yes |
| [Streaming](Streaming/README.md) | `Runic::Streaming` | STREAM-1 (slice 11c) | yes |

A group is a folder (and at most an umbrella target): it has no code of its own. Every module lives at
`Engine/SimulationCore/<Module>/` with the same shape; see [the Engine README](../README.md).
