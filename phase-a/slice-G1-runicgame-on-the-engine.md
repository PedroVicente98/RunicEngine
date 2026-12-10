# G1 · RunicGame on the Engine

Package: GAME-0 ([RunicGame#6](https://github.com/PedroVicente98/RunicGame/issues/6)). Done on 10 December 2026, on
RunicGame's `phase/a`; the RunicDocs Game modules table is on RunicDocs' local `main`.

## What was built

- **No submodules.** RunicGame lost `external/RunicEngine`, `external/RunicPlatform` and `.gitmodules`. The Engine is a
  source tree found by its path: `RUNIC_ENGINE_DIR`, by default the sibling checkout `../RunicEngine`. GAME-1 moves the
  path and the Engine's version into `RunicGame.runicproject`.
- **The Platform left the build.** The game reaches it only through the Engine's RunicPlatform plugin
  (`Runic::Online`), and its Go services will reach it through `go.mod`.
- **The catalog in the standalone layout.** In `cmake/RunicGameCatalog.cmake`:
  - Server allows Runic::Online instead of the Platform's server bindings and contracts.
  - Client allows Runic::Client, UI, Camera, Animation and Audio.

  RunicDocs' Game modules table was changed in the same way (local `2ac83cb`).
- **RunicGameClient opens the Engine's window.** It pushes the window layer (SDL3) at the bottom of its stack;
  `--headless` opens none. RunicGameServer is unchanged and links no presentation module.
- **Presets and CI.** The `*-siblings` presets are gone, since the default is now the sibling. CI checks RunicEngine
  out beside RunicGame, on the Engine branch with the same name as the one being built if it exists, otherwise
  `main`. CI also installs the system headers SDL3 needs.

## How to read and run it

Read `RunicGame/CMakeLists.txt` (the Engine's path), then `Source/GameClient/Main.cpp` and `cmake/README.md`.

```sh
cd RunicGame
cmake --preset debug && cmake --build --preset debug && ctest --preset debug             # 9
cmake --preset server-only && cmake --build --preset server-only && ctest --preset server-only  # 6
./Build/debug/bin/RunicGameClient
```

## Decisions

1. **The Engine path defaults to the sibling checkout** until GAME-1's project file names it. This is the "source
   build" of RunicDocs › Engine, Platform and the game project.
2. **CI picks the Engine branch by name.** A phase or slice branch builds against the Engine branch of the same name;
   otherwise CI uses `main`. Until `phase/a` is pushed in both repositories, RunicGame's CI builds against the
   Engine's `main`.
3. **The submodule removal went into the contract commit** (`f5f8124`), because it was staged early. The code commit
   (`34ed141`) holds the build changes.

## Hours

About 1 hour.
