# Renderer › Source/Shaders/Scene

Godot 4.8's scene shader for the Forward+ path, in its `.glsl` format, each file with Godot's MIT header and its line
of origin and otherwise unchanged. The files are not baked: `runic_renderer_embed_sources` (the module's
`CMakeLists.txt`, `Bake/EmbedSources.cmake`) puts them into the program as text (`RendererSceneShaderSources.hpp`), and
the scene shader (`Source/Scene/SceneShaderForwardClustered.cpp`) compiles the template with each material's code at
run time, as Godot does. An include resolves beside the including file.

| File | From Godot (`servers/rendering/renderer_rd/shaders/`) |
| --- | --- |
| `forward_clustered/scene_forward_clustered.glsl` | `forward_clustered/scene_forward_clustered.glsl`: the template (vertex and fragment) |
| `forward_clustered/scene_forward_clustered_inc.glsl` | `forward_clustered/scene_forward_clustered_inc.glsl`: its uniform sets and data |
| `scene_data_inc.glsl`, `light_data_inc.glsl`, `cluster_data_inc.glsl`, `decal_data_inc.glsl` | the same files: the scene, light, cluster and decal data |
| `scene_forward_lights_inc.glsl`, `scene_forward_vertex_lights_inc.glsl`, `area_lights_inc.glsl` | the same files: the lighting functions |
| `scene_forward_gi_inc.glsl`, `scene_forward_aa_inc.glsl` | the same files: GI and anti-aliasing helpers |
| `half_inc.glsl`, `oct_inc.glsl` | the same files: half-precision and octahedral helpers |
| `bicubic_filter_inc.glsl`, `scene_forward_streaming_inc.glsl` | the same files (new in 4.8): the bicubic filter for lightmaps and the texture streaming feedback |
| `tex_blit.glsl`, `samplers_inc.glsl` | the same files: the texture blit's template (a drawable texture's blit, with a `texture_blit` material's code) and the samplers it includes; the texture storage compiles them (REN-6 checkpoint 1, step 5, part 5) |

Filled by REN-3; brought to Godot 4.8 by REN-14 (three-way merges of Godot's 4.7.2 to 4.8 changes); REN-6 adds the
texture blit's (checkpoint 1, step 5, part 5).
