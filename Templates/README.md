# Templates

The project templates the RunicEditor's project manager copies for a new project (RunicDocs › Standalone runtime and
editor › From creating a project to shipping a patch, step 1; `Runic::ProjectManager`, EDT-2). A template is a folder;
New copies it, renames `template.runicproject` to `<Name>.runicproject`, replaces `@RUNIC_GAME_NAME@`,
`@RUNIC_GAME_NAMESPACE@`, `@RUNIC_ENGINE_PATH@` and `@RUNIC_ENGINE_VERSION@` in every file, and makes every folder
the project file names.

| Template | What | Since |
| --- | --- | --- |
| `runic-mmo/` | An online game: the folders of RunicDocs' project file, the RunicPlatform plugin enabled, the four game modules named; CMakeLists.txt finding the Engine by `engine.path`, CMakePresets.json (writes compile_commands.json), go.work, the VS Code tasks and settings (the IDE bridge) | EDT-2 (slice 9) |

The Launcher's template comes with the Launcher.
