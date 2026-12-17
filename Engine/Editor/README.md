# Editor

The RunicEditor's modules, in ImGui: never shipped (RunicDocs › Standalone runtime and editor › The editor). The
RunicEditor program (`Engine/Programs/RunicEditor`) composes them; a game's Editor module adds its own panels through
EditorUI's panel API.

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| [EditorUI](EditorUI/README.md) | `Runic::EditorUI` | EDT-1 (slice 9) | never shipped |
| [ProjectManager](ProjectManager/README.md) | `Runic::ProjectManager` | EDT-2 (slice 9) | never shipped |
| [Inspector](Inspector/README.md) | `Runic::Inspector` | EDT-3 (slice 11) | never shipped |

## Planned modules

| Module | Target | First package | Headless |
| --- | --- | --- | --- |
| Viewport, AssetBrowser, Play, WorldTools, DataTools, AITools, AnimationTools, AttachDocks | `Runic::<Module>` | their EDT, PLAY and DATA packages | never shipped |

A group is a folder (and at most an umbrella target): it has no code of its own. Every module lives at
`Engine/Editor/<Module>/` with the same shape; see [the Engine README](../README.md).
