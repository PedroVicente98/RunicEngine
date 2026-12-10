# Runic::Math — module contract

Group: Foundation · Headless: **yes** · Target: `Runic::Math` (`runic_math`) · Packages: MATH-1

Source: RunicDocs › Architecture › Repositories, build targets and processes (Engine modules, the Math row); Modules,
work packages and the implementation contract (MATH-1); Godot-derived code (Runic::Math; Credit and license); World
space coordinates, cells and activation (Which values are 64-bit). Status: **MATH-1 implemented** (slice 0, Phase A,
branch `phase/a`); the plan is [RunicEngine#203](https://github.com/PedroVicente98/RunicEngine/issues/203). The folder
map is [README.md](README.md).

## Purpose

The Engine's math, in one place below Core: GLM's vector, matrix and quaternion types and the functions the Engine uses,
under Runic names, and Runic geometry (AABB, Plane, Frustum, Ray, Rect, Basis). No other module defines math types or
calls GLM (`checks.repository_math`). Geometry algorithms come from Godot 4.7.2's `core/math`, with their origin marked.
A place in the world is not a vector here: it is Core's 64-bit `WorldPosition`, built on these types.

## Public API

| Header | Holds |
| --- | --- |
| `Math.hpp` | `Vec2`, `Vec3`, `Vec4`, `Quat`, `Mat3`, `Mat4`, `IVec2`, `IVec3`; the 64-bit `DVec3`, `DQuat`, `DMat3`; `kPi`, `kTwoPi`, `kHalfPi`, `kRadiansPerDegree`, `kEpsilon`, the unit axes, `kUp`, `kForward`; `Dot`, `Cross`, `Length`, `LengthSquared`, `Distance`, `Normalize`, `Min`, `Max`, `Abs`, `Clamp`, `Lerp`, `Transpose`, `Inverse`; `IdentityQuat`, `Conjugate`, `AngleAxis`, `LookRotation`, `Slerp`, `ToMat3`; `IdentityMat4`, `ComposeTransform`, `TransformPoint`, `TransformDirection`; `IsEqualApprox`, `IsZeroApprox` |
| `AABB.hpp` | `AABB` (corner and size): points, overlap, enclosure, merge, intersection, growth, corners, support, rays, segments, planes; `RayHit` |
| `Plane.hpp` | `Plane` (unit normal and distance): signed distance, sides, projection, rays, segments, the point of three planes |
| `Ray.hpp` | `Ray` (origin and unit direction) against boxes and planes |
| `Frustum.hpp` | `Frustum` (six outward planes) from a view-projection matrix in either clip depth range (`ClipDepth`); points, boxes, corners |
| `Rect.hpp` | `Rect` (2D corner and size), Godot's edge rules |
| `Basis.hpp` | `Basis`: a 3×3 stored as rows (`kStorage == StorageOrder::Rows`), with `ToMat3`/`FromMat3`, quaternion and scale, inverse, transpose, orthonormalization |

### Conventions (pinned by `Tests/ConventionTests.cpp`)

- Matrices are column-major as GLM keeps them: `m[c]` is column `c`, an affine `Mat4` keeps its translation in `m[3]`,
  and a vector is transformed as `m * v`. `ComposeTransform` is T · R · S.
- Right-handed axes, +Y up; a camera's and a model's local front is −Z (`kForward`).
- `Quat(w, x, y, z)`.
- `Basis` stores **rows**, as Godot's does, so code derived from Godot reads `rows[i][j]` unchanged; it still transforms
  column vectors (`Basis * v`), and `ToMat3` hands GLM the columns. The convention is in the type (`Basis::kStorage`).
- `GLM_FORCE_EXPLICIT_CTOR` is a PUBLIC definition: a `DVec3` becomes a `Vec3` (or back) only explicitly.
- Approximate comparison is Godot's: within `kEpsilon` (Godot's `CMP_EPSILON`), scaled by the magnitude.
- A `Frustum`'s normals point outward (Godot's), so a point is inside when it is above no plane. `ClipDepth` says
  which range the projection maps depth to: GLM's default −1..1, or Vulkan's 0..1.

## Owns

The math types and functions every module uses; the geometry types and their algorithms.

## Does not own

- The 64-bit world-space types (`WorldPosition`, `WorldDelta`, `ToLocal`): Core (CORE-1), on these types.
- Region frames, cells and spatial queries: Spatial. Physics shapes and queries: Physics (Jolt).
- A camera and its projection parameters: Core's RenderData (the Camera struct) and the Camera module.
- SIMD batches of transforms and the GPU instance layout: the Renderer (REN-2 and later).

## Allowed dependencies

Catalog row: no Runic module. Third parties: GLM 1.0.3 (PUBLIC, the approved exception: GLM types under Runic names
appear in every public header) and the C++ standard library.

## Forbidden dependencies

Every Runic module, including Core: Math sits below it. No third party but GLM.

## Threading and tick model

Values and pure functions: no state, no allocation, safe on every thread. Nothing reads a clock.

## Data ownership

Every type is a plain value the caller owns.

## Integration points

- Core includes `Math.hpp` for its world-space and RenderData types and links Runic::Math PUBLIC, so every module
  that links Core sees Math.
- Godot-derived modules (Renderer, Text, Audio, Animation, from slice 2) translate Godot's `Vector3`, `Basis`, `AABB`,
  `Plane`, `Projection` and `Rect2` to these types inside their own code; a Godot algorithm on one of these types lives
  here, with its origin.

## Where the code lives

| Folder | Holds |
| --- | --- |
| `Public/` | The headers above |
| `Source/Geometry/` | The geometry algorithms (derived from Godot's `core/math`) and the out-of-line functions of `Math.hpp` |
| `Tests/` | `RunicMathTests`: conventions, geometry, Basis, the benchmark |

**Origin** (RunicDocs › Godot-derived code › Credit and license): every derived file keeps Godot's whole MIT header and
an origin line.

| Runic file | Godot file (4.7.2-stable, ed1daf0b) |
| --- | --- |
| `Public/AABB.hpp`, `Source/Geometry/AABB.cpp` | `core/math/aabb.h`, `core/math/aabb.cpp` |
| `Public/Plane.hpp`, `Source/Geometry/Plane.cpp` | `core/math/plane.h`, `core/math/plane.cpp` |
| `Public/Frustum.hpp`, `Source/Geometry/Frustum.cpp` | `core/math/projection.cpp` (plane extraction), `core/math/aabb.h` (`intersects_convex_shape`) |
| `Public/Rect.hpp`, `Source/Geometry/Rect.cpp` | `core/math/rect2.h` |
| `Public/Basis.hpp`, `Source/Geometry/Basis.cpp` | `core/math/basis.h`, `core/math/basis.cpp` |
| `Source/Geometry/MathFunctions.cpp` (`IsEqualApprox`) | `core/math/math_funcs.h` |

`Ray.hpp`, `Math.hpp` and the tests are not derived.

## Work packages

| Package | Scope | Done when | Status |
| --- | --- | --- | --- |
| MATH-1 | Runic::Math, below Core: GLM types under Runic names (vectors, matrices, quaternions) and Runic geometry (AABB, Plane, Frustum, Ray, Rect, a Basis whose row or column convention is written in the type); the math types move out of Core; geometry algorithms from Godot carry their origin | No other module defines math types; a test pins each type's convention, and a GLM matrix costs what Godot's does in the benchmark | **Implemented** (slice 0): `RunicMathTests` passes; `checks.repository_math` passes; the benchmark compares in Release (see the slice note) |

## Future extensions

- 64-bit geometry (a double AABB for region-scale bounds) when a package needs it; today Spatial keeps its volume math
  in `DVec3`.
- `Transform3D` (Basis and origin) if Godot-derived code needs one beyond `Mat4` (REN-2 decides).
- Color types: the Renderer's (REN-2), unless several modules share them.
