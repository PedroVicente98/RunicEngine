# @RUNIC_GAME_NAME@

A game on RunicEngine, made from the runic-mmo template. Open `@RUNIC_GAME_NAME@.runicproject` in the RunicEditor.

| Folder | Holds |
| --- | --- |
| `Content/` | Source assets the Importer reads |
| `World/` | Worlds, regions and prefabs (`.runicscene`, `.runicprefab`) |
| `Data/` | Data files: play configurations, input maps, tables |
| `UI/` | The player UI's documents and styles |
| `Scripts/` | Lua scripts |
| `Settings/` | One settings file per module |
| `Source/` | The game's C++ modules: Shared, Server, Client, Editor |
| `Services/` | The game's Go services (`go.work`) |
| `Deploy/` | How the game is deployed |
| `Build/` | Build trees and caches (not in git) |

```sh
cmake --preset debug && cmake --build --preset debug   # compile_commands.json lands in Build/debug for the IDE
```

The Engine is the checkout `@RUNIC_GAME_NAME@.runicproject` names (`engine.path`), version @RUNIC_ENGINE_VERSION@.
