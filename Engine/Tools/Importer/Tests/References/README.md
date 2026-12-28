# Runic::Importer › Tests/References

What Godot 4.8 made, for the Importer's tests to match, each folder with the Godot project and scripts that made it
(IMP-4). The binary is the release's `Godot_v4.8-stable_linux.x86_64` (4.8.stable.official.6b1d9928d); both outputs are
deterministic (two runs give the same bytes).

| Folder | Holds | Made by |
| --- | --- | --- |
| `Lods/` | `lods.bin`: eleven fixed meshes and the LODs Godot 4.8's `ImporterMesh.generate_lods` gives them | `make_lods.gd` |
| `LodPipeline/` | `lod_pipeline.glb` (a wobbly sphere and a hard-edged box), its import settings, and `lod_pipeline.bin`: Godot's ImporterMesh input for each mesh and the imported ArrayMesh (vertices, indices, LODs, shadow mesh) | `make_glb.gd`, `strip_tangents.py`, Godot's import, `dump_import.gd` |

To make them again, from each folder (`G` is the Godot binary):

```sh
# Lods/
$G --headless --path . --script make_lods.gd
# LodPipeline/: the glb, without the tangents Godot's exporter adds (Runic's Importer reads none), then Godot's import
# with lod_pipeline.glb.import's settings (LODs and shadow meshes on, tangents and compression off), then the dump
$G --headless --path . --script make_glb.gd
python3 -I strip_tangents.py lod_pipeline.glb
$G --headless --path . --import
$G --headless --path . --script dump_import.gd
```

The layout of the `.bin` files is in the head of `make_lods.gd`; `ImporterMeshTests.cpp` reads them. Godot's
`.godot/` folder and `.uid` files are not kept.
