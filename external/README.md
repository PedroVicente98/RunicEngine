# external

Code this repository did not write. Nothing here is edited by hand, and nothing here is in git except this file.

| Folder | What | How it gets here |
| --- | --- | --- |
| `glm-1.0.3/`, `flecs-4.2.0/`, `JoltPhysics-5.6.0/` | Pinned third parties, downloaded when a configured module links them (GLM: Runic::Math, Flecs: Runic::ECS, Jolt: Runic::Physics) | Downloaded on configure by [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) |
| `googletest-1.17.0/` | The C++ test framework, only when tests are on | Downloaded by [cmake/RunicTesting.cmake](../cmake/RunicTesting.cmake) |

Every library is a pinned archive (URL and SHA-256) that the build downloads; each folder name carries its version, so
changing a pin downloads a new tree instead of silently reusing an old one. Generated objects and libraries stay in
the selected `build/` directory. There are no submodules: Godot's code is not a dependency but a source copied once
into the modules that derive from it, each file with Godot's MIT header and its origin (RunicDocs › Godot-derived
code). Folders of earlier pins, and the `godot/`, `godot-cpp/` and `scons-venv/` folders of version 4, are no longer
used and can be deleted.
