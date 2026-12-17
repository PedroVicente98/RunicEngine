# Foundation

The base every other module builds on: the math vocabulary, plain value types, the entry point and the layer stack, typed event buffers, content IDs and asset loading. Every module here is headless.

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| [Math](Math/README.md) | `Runic::Math` | MATH-1 (slice 0) | yes |
| [Core](Core/README.md) | `Runic::Core` | CORE-1 (slice 1) | yes |
| [Application](Application/README.md) | `Runic::Application` | APP-1 (slice 1) | yes |
| [Events](Events/README.md) | `Runic::Events` | EVT-1 (slice 7) | yes |
| [Content](Content/README.md) | `Runic::Content` | CNT-1 (slice 9; planned for 12, moved by the owner on 17 December 2026) | yes |
| [Assets](Assets/README.md) | `Runic::Assets` | ASSET-1 (slice 12) | yes |

A group is a folder (and at most an umbrella target): it has no code of its own. Every module lives at
`Engine/Foundation/<Module>/` with the same shape; see [the Engine README](../README.md).
