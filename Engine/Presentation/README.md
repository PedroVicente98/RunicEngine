# Presentation

The client side: the window, the renderer derived from Godot, text, UI, the client runtime and render extraction,
the camera, animation, audio and the development overlay. No headless target may reach these modules.

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| [Window](Window/README.md) | `Runic::Window` | WIN-1 (slice 1) | no (presentation) |
| [Renderer](Renderer/README.md) | `Runic::Renderer` | REN-1 (slice 2) | no (presentation) |
| [Client](Client/README.md) | `Runic::Client` | CLI-1 (slice 8; built on the preview) | no (presentation) |
| [DevOverlay](DevOverlay/README.md) | `Runic::DevOverlay` | DEV-1 (slice 5) | no (presentation; development builds only) |

## Planned modules

No folder yet: a module's folder appears with its first package (RunicDocs › Repositories, build targets and
processes › Engine modules).

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| Text | `Runic::Text` | TXT-1 (slice 28) | no (presentation) |
| UI | `Runic::UI` | UI-1 (slice 28) | no (presentation) |
| Animation | `Runic::Animation` | ANIM-1 | no (presentation) |
| Audio | `Runic::Audio` | AUD-1 | no (presentation) |
| Camera | `Runic::Camera` | CAM-1 | no (presentation) |

A group is a folder (and at most an umbrella target): it has no code of its own. Every module lives at
`Engine/Presentation/<Module>/` with the same shape; see [the Engine README](../README.md).
