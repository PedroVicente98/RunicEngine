# Runic::Math

Foundation · Headless: yes · Packages: MATH-1, MATH-2 · Status: MATH-1 implemented (slice 0), MATH-2 implemented (slice 14a); contract in
[ARCHITECTURE.md](ARCHITECTURE.md)

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): GLM types under Runic names
(vectors, matrices, quaternions) and Runic geometry (AABB, Plane, Frustum, Ray, Rect, a Basis whose row or column
convention is written in the type); geometry algorithms from Godot carry their origin

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): no Runic module; GLM (public)

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `Math.hpp` (types, constants, functions) and the geometry headers: `AABB.hpp`, `Plane.hpp`, `Ray.hpp`, `Frustum.hpp`, `Rect.hpp`, `Rect2i.hpp`, `Basis.hpp`; `Approx.hpp` (the approximate comparisons, derived). | MATH-1 (slice 0) |
| [`Source/Geometry/`](Source/Geometry/README.md) | The geometry algorithms, derived from Godot 4.8-stable's `core/math`, and the out-of-line functions of `Math.hpp`. | MATH-1 (slice 0) |
| `Tests/` | `RunicMathTests`: the conventions, the geometry, Basis and the GLM-versus-Godot benchmark. | MATH-1 (slice 0) |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract, with the Origin table. | MATH-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call and the public `GLM_FORCE_EXPLICIT_CTOR`. | MATH-1 |

## Origin

Godot Engine 4.8-stable (6b1d992), MIT; each derived file keeps Godot's header and an origin line. The table of
files is in [ARCHITECTURE.md](ARCHITECTURE.md#where-the-code-lives).

## Sources

- RunicDocs › Architecture › Godot-derived code (Engine) › Runic::Math
- RunicDocs › Architecture › Modules, work packages and the implementation contract › MATH-1
