# RunicEngine

RunicEngine is an open-source (MIT) C++20 standalone engine for large online games: a headless multi-rate simulation on Flecs and Jolt, 64-bit world space, gameplay and combat toolkits, AI, water and environment, realtime replication and distributed simulation, a renderer, text, audio and animation derived from Godot 4.7.2's code and rewritten in Runic types, the RunicEditor in ImGui, the Importer and the Cooker.

It is one of three repositories. RunicGame (proprietary) is a project the RunicEditor opens; RunicPlatform (MIT) is the online backend that puts a game at scale, reached through the Engine's RunicPlatform plugin. The Engine contains no game rules or content, and its core depends on neither.

## Status

Version 5 of the architecture (9 December 2026) made the Engine standalone. The preview of version 4's slices 1 to 11
(built on Godot) was merged into `main` on 10 December 2026, and Phase A rebuilds them without Godot on the branch
`phase/a` (slice notes in `phase-a/`). Slice 0, Build without Godot, removes Godot, godot-cpp and SCons, moves the
module catalog to the standalone layout, adds Runic::Math below Core and applies the name review (Runic::World is
Runic::Spatial; EndOfFrame, TickBoundary and SyncPoint; Inspector and Panel). The build is described in
[cmake/README.md](cmake/README.md); the plan and the status of every slice and package are in RunicDocs (Development).

## Build

Requires CMake 3.24+, Ninja, a C++20 compiler (GCC 13+ or Clang 18+) and git.

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug          # everything, with the tests
cmake --preset headless && cmake --build --preset headless && ctest --preset headless # what a server is built from
cmake --preset asan && cmake --build --preset asan && ctest --preset asan             # headless, ASan and UBSan
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan             # headless, ThreadSanitizer

./build/debug/bin/RunicServer --quit-after 600    # the development server: the fixed 60 Hz loop
./build/debug/bin/RunicClient --quit-after 600    # the development client (a window from slice 1)
```

| Dependency | Pin |
| --- | --- |
| GoogleTest | 1.17.0 (tests only) |
| Flecs | 4.2.0 (Runic::ECS) |
| GLM | 1.0.3 (Runic::Math) |
| Jolt Physics | 5.6.0 in double precision, SIMD from the CPU baseline (Runic::Physics) |

Third-party archives are downloaded on configure into versioned folders in `external/` (git-ignored) with SHA-256
checks and reused afterwards; when a pin moves, an existing build folder switches to the new folder on its next
configure. Editors: open `Runic.code-workspace` for the Engine, Platform, Game and Docs folders; `.vscode/` has build,
test and sanitizer tasks and launch configurations for RunicServer and RunicClient.

## Third-party code

RunicEngine contains code derived from the Godot Engine 4.7.2-stable (MIT): Runic::Math's geometry today, and from
slice 2 the renderer, then text, audio and animation. Godot's code is copied once and rewritten in Runic types, which
removes the cost of Godot's API shape and keeps its algorithms; each derived file keeps Godot's header and its origin.
The notices are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Documentation

The architecture, the roadmap and the status of every package live in one place, the RunicDocs vault
([pedrovicente98.github.io/RunicDocs](https://pedrovicente98.github.io/RunicDocs/)): this repository keeps no copy.
Next to the code:

- [Engine/README.md](Engine/README.md) — the groups, modules and programs, which of them have folders; each module's
  own `README.md` and `ARCHITECTURE.md`
- [cmake/README.md](cmake/README.md) — the build helpers, the checks, the presets and CI
- [Templates/README.md](Templates/README.md) — the templates the RunicEditor's project manager makes new projects from
- [CLAUDE.md](CLAUDE.md) — rules for Claude Code sessions in this repository
- `docs/` will hold the generated API documentation (Doxygen, later)

## License

MIT. Third-party libraries keep their own licenses.
