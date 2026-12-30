# Renderer › Tests/References

Reference scenes (REN-3; RunicDocs › Godot-derived code › Godot itself is the reference). Each folder is a Godot
project that the **official Godot 4.8 binary** renders (4.7.2 until REN-14 rendered them again). The Runic test builds the same scene and compares its image
with Godot's: 99% of the pixels must be within 8/255 on every channel (the owner's tolerance, 2026-12-11).

| Folder | Scene | Test |
| --- | --- | --- |
| `first_lit_scene/` | A unit cube on a 10 m checkered plane, a sun with an orthogonal shadow, a perspective camera; the material is `lit.gdshader` on both sides | `SceneRenderer.MatchesGodotsImageOfTheFirstLitScene` |
| `standard_materials/` | No image (REN-6 checkpoint 1, step 6, part 6): 52 configurations of StandardMaterial3D and ORMMaterial3D (`configurations.txt`) and a ShaderMaterial of `groups.gdshader`; the test sets the same values and compares the text | `MaterialResources.StandardMaterialsWriteGodotsShaders`, `MaterialResources.AShaderMaterialListsItsParametersAsGodotDoes` |

Each folder holds:
- `project.godot`, the settings the scene depends on (no anti-aliasing);
- `render.gd`, which builds the scene, renders it and writes the results;
- the inputs (`lit.gdshader`, `checker.png`);
- the outputs: `reference.png`, its raw RGBA8 pixels `reference.rgba`, and `scene.txt`, every number of the scene (mesh
  arrays, transforms, the light, the camera, the environment, the materials and the texture) as Godot holds them.

`standard_materials/` holds `project.godot`, `render.gd`, its inputs (`configurations.txt`, `groups.gdshader`) and
`materials.txt`: for each configuration the shader Godot's BaseMaterial3D writes, its parameters' values, the material's
property list and its next pass, then the ShaderMaterial's property list, values and revert values. Scripts cannot call
`get_shader_rid`: `render.gd` reaches each material's shader through `inspect_native_shader_code`, which hands the RID
to the group Godot's shader source visualizer joins. To write it again, in its folder:

```sh
DISPLAY=<an X display> VK_DRIVER_FILES=<Mesa's lvp_icd.json> <Godot_v4.8-stable_linux.x86_64> \
    --path . --script render.gd --rendering-driver vulkan --resolution 64x64 --windowed
```

To render a scene again (after changing it, or for a new Godot version):

```sh
GODOT=<Godot_v4.8-stable_linux.x86_64> DISPLAY=<an X display, e.g. an Xvfb> \
VK_DRIVER_FILES=<Mesa's lvp_icd.json> ./render_reference.sh first_lit_scene first_lit_scene/reference.png
```

The references here were rendered on lavapipe (Mesa's CPU Vulkan driver), so they do not depend on a GPU vendor. Godot's
own NVIDIA render of `first_lit_scene` matches its lavapipe one on 99.997% of the pixels (4.7.2). Godot 4.8's lavapipe
image is within 8/255 of 4.7.2's on every pixel (79.5% identical); Runic's lavapipe image is within 1/255 of 4.8's on
every pixel, its NVIDIA image within 8/255 on 99.997% (28 December 2026; the test prints its share each run).
