# Runic::Inspector

The editor's inspectors over runtime modules and the Panels that draw them. Contract:
[ARCHITECTURE.md](ARCHITECTURE.md). Group: Editor (never shipped).

| Folder | Holds | Filled by |
| --- | --- | --- |
| `Public/` | `PhysicsPanelModel.hpp` (the Physics Panel's model), `PhysicsPanel.hpp` (its Panel) | EDT-3 (slice 11) |
| [`Source/Physics/`](Source/Physics/README.md) | The Physics Panel's model and the Physics Panel | EDT-3 (slice 11) |
| `Tests/` | `RunicInspectorTests`: the model and the Panel | EDT-3 (slice 11) |

Sources: RunicDocs › Repositories, build targets and processes (Engine modules, the Inspector row); Modules, work
packages and the implementation contract (EDT-3); Tools (Engine); Debug drawing (Engine).
