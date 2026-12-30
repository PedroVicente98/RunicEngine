# Source/Storage/Ltc

Godot 4.8's lookup tables of the area lights (linearly transformed cosines, Eric Heitz's fit of the BRDF), copied
unchanged from `servers/rendering/storage/ltc/` (Godot Engine 4.8-stable, 6b1d992; Godot's MIT license, whose
`COPYRIGHT.txt` names no other license for them). They are data, so they carry no header: this note is their line of
origin.

| File | From Godot | SHA-256 |
| --- | --- | --- |
| `ltc_lut1.dds` | `servers/rendering/storage/ltc/ltc_lut1.dds`, unchanged | `01d2c4c78a7029642e7fae3ac6dadcdb16dd736a46e8b33f205e88fc00ca9344` |
| `ltc_lut2.dds` | `servers/rendering/storage/ltc/ltc_lut2.dds`, unchanged | `d7a6f5cbe45f5102b76b89e5b2cda09c8a1a2b69473d91132e41a8ae00f1f3da` |

Each is a 148-byte DDS header and 64 x 64 RGBA 32-bit floats. The module's `CMakeLists.txt` writes them into
`RendererLtcLut.hpp` (build tree) with `Bake/MakeLtcLut.cmake`, as Godot's `make_ltc_lut.py` writes `ltc_lut.gen.h`;
the forward renderer makes its two LTC textures from them (`_update_render_base_uniform_set`, bindings 18 and 19).
Filled by REN-6 (checkpoint 1, step 6, part 4).
