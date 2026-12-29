# REN-6 checkpoint 1, step 6, so far (no build reads this folder)

Step 6 ports Godot 4.8's scene renderer: about 19,200 lines in four parts (D120 in RunicDocs › Active development
decisions, provisional; phase-b/README.md › Open items). Part 1 is Godot's `scene_shader_forward_clustered` whole
(`.h` 396 + `.cpp` 1,085 lines) on Godot's pipeline hash map, `pipeline_hash_map_rd.h` (242 lines), which comes
forward from checkpoint 7 (D121). Its work so far is kept here, unbuilt, as D4 says; part 1's own commit puts the files
in their places and removes this folder.

- `tree/PipelineHashMapRd.hpp` → `Engine/Presentation/Renderer/Source/Shaders/`: Godot's `PipelineHashMapRD` whole.
  Its background compilations are jobs on the device's worker pool (Core's `WorkerPool`, as ShaderRD's, D54); without
  a pool a compilation runs on the calling thread. A task owns its job group, so a task whose pipeline arrived is
  waited for before it is freed: Godot drops its task id without waiting and its pool keeps the task until exit (P68).
  It compiles with the Renderer's flags, no warning, on GCC and Clang (an instantiation in a scratch file); it is not
  yet built into the Renderer or tested.

Status (29 December 2026, 15:05): Godot's `scene_shader_forward_clustered` and `pipeline_hash_map_rd` are read whole,
with the pipeline choice of `render_forward_clustered.cpp`'s `_render_list_template` and `worker_thread_pool.cpp`'s
task completion. Still to do in part 1: `SceneShaderForwardClustered.hpp` and `.cpp` rewritten whole (the 50 variants
in Godot's four groups, the pipeline key and its hash, the ubershader constants, the debug shadow splits material, the
material feedback buffer, the shadow sampler, the shader list and `set_default_specialization`, Godot's `PI`, `TAU`
and `E` renames, which Runic's compiler actions lack, P69); the uniform set numbers and the general defines moved to
`RenderForwardClustered`, as Godot has them; the forward renderer, the cull and the scene renderer on the new API; the
tests, the three presets, the docs.
