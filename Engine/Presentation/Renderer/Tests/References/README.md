# Renderer › Tests/References

Reference scenes (REN-3; RunicDocs › Godot-derived code › Godot itself is the reference). Each folder is a Godot
project that the **official Godot 4.8 binary** renders (4.7.2 until REN-14 rendered them again). The Runic test builds the same scene and compares its image
with Godot's: 99% of the pixels must be within 8/255 on every channel (the owner's tolerance, 2026-12-11).

| Folder | Scene | Test |
| --- | --- | --- |
| `first_lit_scene/` | A unit cube on a 10 m checkered plane, a sun with an orthogonal shadow, a perspective camera; the material is `lit.gdshader` on both sides | `SceneRenderer.MatchesGodotsImageOfTheFirstLitScene` |
| `standard_materials/` | No image (REN-6 checkpoint 1, step 6, part 6): 52 configurations of StandardMaterial3D and ORMMaterial3D (`configurations.txt`) and a ShaderMaterial of `groups.gdshader`; the test sets the same values and compares the text | `MaterialResources.StandardMaterialsWriteGodotsShaders`, `MaterialResources.AShaderMaterialListsItsParametersAsGodotDoes` |
| `textures/` | REN-6 checkpoint 1's texture scene (step 7): each of Godot's 49 image formats on an unshaded quad (its color and alpha through its sRGB and linear views), a texture with mipmaps (levels 0 to 3), a 2D array, a cube map, a cube map array and a 3D texture; the images' bytes are in `textures.bin` | `ReferenceScenes.TexturesMatchGodotsImage` |
| `shader_conditions/` | No image (REN-6 checkpoint 1, step 7, part 3): 101 preprocessor conditions (`conditions.txt`), each in a `#if` and in a `#elif`; Godot's verdict is the code its Shader resource hands the server | `ShaderPreprocessor.DecidesConditionsAsGodot48Does` |
| `scene_math/` | No image (REN-6 checkpoint 2, step 1): 133 cases of the math the culling calls (the projections and their values, their planes and endpoints under three cameras, convex mesh points, point, plane and box transforms, the inverses, `looking_at`, normalization, the AABB functions), each number as Godot 4.8 computed it | `SceneMath.GivesGodot48sResultsBitForBit` |
| `materials/` | REN-6 checkpoint 1's material scene (step 7): StandardMaterial3D's and ORMMaterial3D's features, a feature or two a cell (ten by seven), on spheres and quads in front of a wall under a sun with an orthogonal shadow; each cell is compared on its own as well, but the alpha hash's, which is each GPU's own | `ReferenceScenes.MaterialsMatchGodotsImage` |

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

`shader_conditions/` holds `project.godot`, `render.gd`, its input `conditions.txt` and `conditions_reference.txt`: for
each condition, the code Godot's Shader resource hands the server (`RenderingServer.shader_get_code`) with the condition
in a `#if`, then in a `#elif`, which is the preprocessed code, or the code as written when Godot's preprocessor refused
the condition (`Shader::set_code` keeps it then). It is written by the same command as `standard_materials/`, in its
folder.

`scene_math/` holds `project.godot`, `render.gd` (the cases) and `math_reference.txt`: a line per case, its kind, its
inputs and, after `=`, Godot's results, each number written as the hexadecimal of its float's bits (a boolean is 0 or 1,
a projection its 16 numbers column by column, a transform its basis's columns then its origin, a plane its normal then
its distance, a box its position then its size). It needs no window and no GPU; in its folder:

```sh
<Godot_v4.8-stable_linux.x86_64> --headless --path . --script render.gd
```

`textures/` holds `project.godot`, `render.gd`, the shaders that show each texture (`show_*.gdshader`) and the outputs,
with `textures.bin`: every image's bytes as Godot holds them, mipmaps included, which the test uploads unchanged. The
compressed images are Godot's compressors' output, on the CPU (`compress_with_gpu` is off); the formats no compressor
writes take the blocks of a format of the same block size. Its viewport is 960x540, the size the script below takes as
its third argument.

`materials/` holds `project.godot`, `render.gd` (the cells' materials as property=type:value settings, the textures made
in the script) and the outputs, with `textures.bin` as in `textures/` and, in `scene.txt`, each cell's square in the
image, which the test compares on its own. Its viewport is 1280x720. The script names what the scene leaves out and why.

To render a scene again (after changing it, or for a new Godot version):

```sh
GODOT=<Godot_v4.8-stable_linux.x86_64> DISPLAY=<an X display, e.g. an Xvfb> \
VK_DRIVER_FILES=<Mesa's lvp_icd.json> ./render_reference.sh first_lit_scene first_lit_scene/reference.png
    # the texture scene: ./render_reference.sh textures textures/reference.png 960x540
    # the material scene: ./render_reference.sh materials materials/reference.png 1280x720
```

The references here were rendered on lavapipe (Mesa's CPU Vulkan driver), so they do not depend on a GPU vendor. Godot's
own NVIDIA render of `first_lit_scene` matches its lavapipe one on 99.997% of the pixels (4.7.2). Godot 4.8's lavapipe
image is within 8/255 of 4.7.2's on every pixel (79.5% identical); Runic's lavapipe image is within 1/255 of 4.8's on
every pixel, its NVIDIA image within 8/255 on 99.997% (28 December 2026; the test prints its share each run).
