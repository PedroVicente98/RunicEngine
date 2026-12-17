# Tools

Code that never ships to players: the Importer, the Cooker and PCG. They run inside the RunicEditor and headless on
build machines (`runic-cook`).

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| [Importer](Importer/README.md) | `Runic::Importer` | IMP-1 (slice 12) | tool (never shipped to players) |
| [Cooker](Cooker/README.md) | `Runic::Cooker` | COOK-1 (slice 12; first built on the preview) | tool (never shipped to players) |

## Planned modules

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| PCG | `Runic::PCG` | PCG-1 | tool |

The editor's own modules (EditorUI, ProjectManager, Viewport, Inspector, ...) are in the Editor group, from slice 9.
A group is a folder (and at most an umbrella target): it has no code of its own. Every module lives at
`Engine/Tools/<Module>/` with the same shape; see [the Engine README](../README.md).
