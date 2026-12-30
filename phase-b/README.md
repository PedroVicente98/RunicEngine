# phase-b/ — Phase B on one branch

The state of the Phase B run (slices 14a to 23): the whole Godot 4.8 port, one to one, then Runic's own work on top of
it. How the run works, its prompt, what may be decided alone and when to stop: RunicDocs › Architecture › Continuous
development (Engine). This file only holds where the run is.

The branch `phase/b` was cut on 26 December 2026 from `stage-a-part-2` (225572a), which holds the finished Phase A and
is not in `main` yet. RunicDocs' changes go to its own branch `phase/b`.

**The owner's directive of 28 December 2026** replaces the run's stops and adds to its rules: the run goes on until the
owner says stop, through the whole Godot port (ray tracing included), then the rest of the Engine (its APIs and
foundation, in the roadmap's order, starting with a 500-player battle benchmark on Flecs and Jolt), which the directive
put on a new branch and the owner's word of 29 December keeps on `phase/b` (D122); it takes every decision alone and records each with the alternatives it left out; each repository
keeps only `main`, `phase/a` and `phase/b`; and RunicDocs' `main` › Active development shows the run live (state,
timeline, decisions, problems, metrics, commits). Work that does not build yet is committed as a patch under
`phase-b/wip-<package>/`, which no build reads, instead of on a package branch.

**The owner's word of 29 December 2026:** at 09:12, "continue up to material editor" (slice 18); at 15:19, up to
slice 20 · World UI instead, all on `phase/b` (D122). The run goes on through the port, the 500-player battle benchmark
and slices 15 to 20, and stops there with its report. The owner then reviews everything (the port and slices 17 to 20
above all), adjusts case by case and merges `phase/b` into `main`; until then every decision stays provisional. Two
things wait for that end, with the owner at the computer: `programs.runic_editor_viewports` with the session unlocked
(P1), and the untracked `first_lit_scene_runic.ppm` at the repository's root, which the owner deletes.

## Start here

1. `phase-b/setup.sh` (Godot's source and binary, the tools).
2. The first line below that is not Done is the next work. **Next step** says exactly where a stopped session was.
3. RunicDocs › Godot port map lists the Godot files of each line; the Godot parity table, the techniques.

**Next step:** REN-6 checkpoint 2 (slice 14b), scene culling, step 4: the light culler. The checkpoint's Godot files
are read whole (`renderer_scene_cull`, `rendering_light_culler`, `renderer_scene_occlusion_cull`, `dynamic_bvh` and the
raycast module's `raycast_occlusion_cull`, 10,041 lines; `renderer_geometry_instance` came in checkpoint 1), so it goes
in six steps (provisional split, D156, reordered by D158), each read whole, built, checked on the three presets and
committed on its own:

   1. The foundations: `dynamic_bvh` whole; `bin_sorted_array` (on a `std::vector`, as checkpoint 1 has Godot's
      `PagedArray`, so in the Renderer, not Core); the geometry and math the cull, the light culler and the occlusion
      culler call (`compute_convex_mesh_points`, the AABB, plane, projection and transform functions), with Godot's
      tests where it has them. **Done** (fbfb742): DynamicBVH and BinSortedArray whole in `Source/Scene` (Godot tests
      neither: both are checked against a search of every element); the culling's math gives Godot 4.8's bits on the 133
      cases its binary computed (`Tests/References/scene_math`, 3,930 numbers), with the Renderer built without fused
      multiply-adds as Godot is, and Godot's float factors, double steps and signed zeros (D157); Godot's projection,
      AABB and convex-points tests pass; `clear()`'s stale leaf count is Godot's and kept (P98); what Math does
      otherwise than Godot is reported to it (Open items).
   2. The occlusion culling: `renderer_scene_occlusion_cull` and `raycast_occlusion_cull` whole, on Embree 4.4.0 built
      as Godot builds it. **Done** (c01e694): Godot's base with its depth buffer and the raycast module's culling whole
      in `Source/Scene`, the scene renderer keeping one as Godot's module makes it, the viewports adding, placing,
      sizing and removing their buffers and giving the debug texture; Embree 4.4.0 at Godot's pin, built from Godot's 44
      sources with its configuration and flags; the scenes built by jobs of Core's pool that join Embree's commit, so
      Embree starts no thread (D159). Godot has no test of it: 12 tests check the depth buffer, the occlusion test and
      its timers, the jitter, each pixel's depth against walls on the calling thread and on a pool, a scenario's changes
      and the threads, and a GPU test the viewports' buffers and the debug texture read back. Godot's bugs kept (P100,
      P101, P104); its `commit_done` race gone with the jobs' atomic group (P102); flush-to-zero where Godot sets it
      (P103, provisional); two raycast files the port map missed (the editor's ray casters) added to it.
   3. The scene cull's state: `renderer_scene_cull`'s cameras, scenarios, instances and their bases, pairing, visibility
      ranges and parents, the dirty-instance update, `update` and `free`, with a pair of trees per cell as RunicDocs ›
      Godot-derived code › The port in one slice says; what a later checkpoint's storage makes waits for it, named in
      place (D97). **Done** (eb598da): Godot's scene cull whole but its frame in `Source/Scene/RendererSceneCull`: cameras
      with their cell, scenarios, instances and their bases, the pairing, visibility ranges and parents, the
      dirty-instance update, `update` and `free`, Godot's cull queries and the occluders. A scenario keeps a pair of trees
      per render cell, made with the cell's first leaf and freed with its last; the pairing and the queries visit the
      cells around a shape and those with a far-reaching leaf, the shape moved into each cell's space in double (D160);
      the occluders reach the occlusion culling in one float space (D161); the trees' optimization goes to one cell a
      frame, in turns (D162). Godot has no test of it: 16 tests, 5 on the CPU for the cells (among them 400 random
      queries checked against every leaf) and 11 on the GPU. Godot's lightmap cast is fixed (P106); a refused visibility
      parent's raised depths (P107) and a skeleton on a multimesh (P108) are Godot's, kept. What a later checkpoint's
      storage makes is named in place (D97).
   4. The light culler: `rendering_light_culler` whole, on the scene cull's instances and bounds (D158).
   5. The scene cull's frame: `render_camera`, `_render_scene` and `_scene_cull` on Core's pool, `_visibility_cull`, the
      directional shadows with the light culler and the occlusion buffers; the cells' offsets reach the forward
      renderer's lists; the facade on the scene cull, Phase A's cull gone.
   6. The reference scenes and the measurements: culling scenes (visible sets equal to Godot 4.8's), the meshes with LODs
      (D145), repeated meshes and multimeshes; culling time at 10,000 and 50,000 instances (Phase A's loop, the port,
      Godot 4.8) and one tree pair per cell against blocks of cells at 1, 5 and 10 km (the open item below); the parity
      rows and the issue comment.

Checkpoint 1 is done: its seven steps are below.

Step 7, the checkpoint's reference scenes, went in three parts (provisional, D145: the meshes with LODs go to checkpoint
2's scenes, where RunicDocs checks the LOD selection), each built, checked on the three presets and committed on its
own:

   1. The texture scene: each of Godot's 49 image formats and its other texture types (mipmaps, a 2D array, a cube map,
      a cube map array, a 3D texture) on an unshaded quad, rendered by Godot 4.8 with the images' bytes; the facade's
      layered and 3D textures (D146). **Done** (6044de8): Runic's image equals Godot's on lavapipe (largest difference
      0/255) and is within 4/255 on NVIDIA; Godot's etcpak decompressor refuses three formats, which is kept (P91); a
      texture the storage refuses no longer leaves its RID allocated (P92).
   2. The material scene: StandardMaterial3D's and ORMMaterial3D's features, a cell each (ten by seven), on spheres and
      quads in front of a wall under a sun with an orthogonal shadow, each cell compared on its own as well; the
      facade's StandardMaterial3D and ORMMaterial3D by their properties (D148), the meshes' colors and second UVs
      (D149), the include loader (D150). **Done** (b30d84e): Runic's image is within 3/255 of Godot's on lavapipe; on
      NVIDIA within 3/255 of Godot's own NVIDIA image, and 99.5% of the reference; the alpha hash is each GPU's own and
      counts within the whole image only (P94); what the scene leaves out is in D151.
   3. The checkpoint's last ten files, which Phase A ported and slice 14a moved to 4.8, checked whole (D152): the seven
      GLSL files and `shader_types` and `shader_warnings` are Godot's; `shader_expression` was not (Phase A evaluated the
      conditions on integers of its own, P95), so it is ported again on Godot's Expression, against Godot's own
      evaluation of a set of conditions. Then the parity rows, the module's docs and the comment on the issue that close
      the checkpoint. **Done** (f92fc1b): the GLSL files are Godot 4.8's text but for the license header, `shader_types`
      Godot's statements but for Runic's names, `shader_warnings` Godot's functions; the conditions run on Godot's
      Expression and its Variant operators (what only the scripts' Expression reaches left out, D153; ASCII
      identifiers, D154; Godot's undefined integer arithmetic as x86-64 gives it, D155), with Godot's `to_int`,
      `hex_to_int` and `bin_to_int`: Godot 4.8's binary decided 101 conditions, each in a `#if` and a `#elif`, and
      Runic's preprocessor decides all 202 as Godot does (Phase A's decided 152); Godot's lost `^` and `~` are kept
      (P96), and `to_int`'s 19-digit wrap (P97).

Step 6, the scene renderer, went in six parts (provisional split: D120 made four, and D125 split the scene renderer in
three once its files were read; Open items), each read whole, built, checked on the three presets and committed on its
own, as step 5 was:

   1. `scene_shader_forward_clustered` whole, on Godot's pipeline hash map (`pipeline_hash_map_rd`, brought forward
      from checkpoint 7, D121). **Done** (ecbf548): the 50 variants in Godot's four groups, the pipeline key and its
      hash, `_create_pipeline` whole, the default, overdraw and debug shadow splits materials, the buffers and the
      shadow sampler; the uniform set numbers and the scene shader's defines in `RenderForwardClustered`, as Godot has
      them, with `_update_shader_quality_settings` and the pipeline choice of `_render_list_template`; a pass's
      instances in Godot's dynamic buffer (D123). The hash map waits for a finished task before freeing it (P68); the
      compiler's actions gain Godot's `PI`, `TAU` and `E` renames (P69).
   2. The scene renderer's interface and data, with no GPU code: `renderer_scene_render` whole (the interface, the
      camera data, the environment and compositor forwarders), `renderer_geometry_instance` (checkpoint 2's file, which
      the interface and the forward renderer's instances need), `storage/render_data` and `render_data_rd` (D118), and
      the three data storages the scene renderer holds or reads, brought forward (D126): `storage/environment_storage`
      (checkpoint 4), `storage/camera_attributes_storage` and `storage/compositor_storage` (checkpoint 5). **Done**
      (f089b82): the interface with every call a renderer implements, the camera data and the 128 forwarders; the
      environment's every setting with Godot's defaults and fallbacks, the white and the tonemapper's parameters; the
      camera attributes; the compositor effects and their motion vector count; the geometry instance's base; the
      render data. Nothing but the tests uses them until part 4: Phase A's cull hands the forward renderer a
      `CulledScene` (its `RenderData`, renamed for Godot's), and `kMaxDirectionalLights` and `kMaxRenderViews` take
      Godot's values from the interface.
   3. The forward renderer's instances, pipelines and lists, from `render_forward_clustered`: the geometry instances
      and their surface caches, the pipelines compiled per surface and per mesh, the render lists and their sorts,
      `SceneState`'s instance buffers, `_fill_render_list`, `_fill_instance_data` and `_render_list_template` whole with
      the ubershader fallback. Phase A's cull makes geometry instances, and Phase A's passes draw Godot's lists.
      **Done** (11b3941): the geometry instances with their surface caches, sort keys, dependencies and motion
      vectors (each holding the renderer that made it; the frame number a source and the redraw request a sink, D127);
      the pipelines compiled ahead per surface and mesh and the global requirements; the render lists on Godot's
      `SortArray` (`core/templates/sort_array.h`), `_fill_render_list`, `_fill_instance_data` with its repeat runs,
      `_render_list_template` with the ubershader fallback; `_setup_environment`, `_setup_render_pass_uniform_set` and
      the shadow passes (`_render_shadow_begin` to `_end`), which the frame needs to draw the lists; the light storage's
      format functions and the render buffer data's, brought forward (D128). Phase A's frame runs through Godot's lists
      in Godot's order (D129): the scene renderer keeps a geometry instance per instance, the debug layers draw through
      pooled ones, the counts are Godot's render info; `update_ubo` stays Phase A's stand-in (D117), with Godot's slip
      on the previous frame's per-view projections kept (P73). The tests reach the private state through a friend
      (D130). The first lit scene is unchanged (99.997% within 8/255).
   4. The frame: `renderer_scene_render_rd` whole and the rest of `render_forward_clustered` (`_render_scene` and
      `_pre_opaque_render`, `_render_shadow_pass`, the base uniform set and the SDFGI pass's, the material, UV2, SDF and
      heightfield passes, the render buffer data, the effects' entry points, the constructor),
      `RenderSceneDataRD::update_ubo` (D117) and `best_fit_normal.glsl`. **Done** (54f5c5b): Godot's RD scene
      renderer (`render_scene`, the post process and tonemap, `render_buffers_create`, `init` with the project's
      settings, the soft shadow filters and kernels, the filters, the panorama and UV2 bakes); the forward renderer's
      `_render_scene` whole in Godot's order with each later module named in place, the render buffers' data, the best
      fit normal and DFG textures, the base set with Godot's LTC tables written at build time (D134), the material, UV2,
      SDFGI and heightfield passes; `update_ubo` whole; Godot's tonemapper brought forward from checkpoint 5 (D132); the
      interface's 32 calls that are wholly a later module's go until it comes (D131); `ERR_FAIL_INDEX_MSG` (D133).
      Phase A's frame is gone: the scene renderer keeps the targets' 3D buffers, the environment from its
      `EnvironmentSpec` and the camera data until the viewport comes, and shows a target through its viewport texture
      (D135); the cull's directional lights and their shadows stand for the light storage until checkpoint 3, and the
      mesh storage reads the compositor storage's motion vector count. The first lit scene is unchanged (99.997%
      within 8/255).
   5. `renderer_compositor` and `renderer_compositor_rd`, `renderer_viewport`. **Done** (6109241): Godot's compositor (the
      caches, storages, utilities, scene shader and forward renderer it makes and owns; the blit's shaders, quad and
      sampler; the frame's clock; `blit_render_targets_to_screen`; the boot image; `finalize`) and Godot's viewports
      whole but for what waits (the canvases with REN-7, the occlusion culling's buffers with checkpoint 2, the shadow
      atlas with checkpoint 3; XR and the Compatibility renderer excluded), `draw_viewports` reaching the scene cull
      through the calls the server gives (D136); the facade on them: a render target is a viewport with its camera,
      `BeginFrame` and `EndFrame` are the server's frame, Phase A's ScreenBlit is gone (D137 to D140). Godot's render
      timestamps, which part 3 had left out, are in the forward and RD scene renderers (P83); the texture storage's
      default clear color starts as Godot's (P84). The first lit scene is unchanged (99.997% within 8/255).
   6. `scene/resources/material`: Godot's `Material`, `ShaderMaterial` and `BaseMaterial3D` with its shader generation,
      which slice 18's material editor edits. **Done** (9f81f3e): Godot's material resources whole and the Shader
      resource they draw with (`scene/resources/shader`, found on the way; the include loader stands for ShaderInclude)
      (D141), on a `ResourceServer` the facade gives and BaseMaterial3D's shared state, flushed as each frame begins
      (D142), with Godot's object model on property tables (D143); StandardMaterial3D's 3.x quirk kept (P87); a texture
      RID checked against the storage before its type is read (P88); the debug layer's materials made by
      StandardMaterial3D (D144). The shaders, parameters and property lists of 52 configurations equal Godot 4.8's.

What calls a later checkpoint's module comes with that checkpoint, named in place (D97), as in step 5.

Step 5, the storage, was done in seven parts (provisional split, D90 in Open items), each read whole, built, checked
on the three presets and committed on its own:

   1. The foundations: `rendering_server_enums`, `storage/utilities`, `framebuffer_cache_rd`, `pipeline_cache_rd`,
      `forward_id_storage`. **Done** (193e632).
   2. Godot's `Image` where the runtime reaches it. **Done** (02e97d5): Godot's Image moved from the Importer to Core
      (D91) with what the texture storage calls; its codec hooks are a table the caller passes (D93); Godot's bcdec,
      etcpak and astcenc decompressors are the Renderer's (D92), with bcdec pinned at Godot's commit and Godot's etcpak
      block decoders as pinned files (D94); third-party code compiles with warnings off, as Godot's (D95).
   3. `texture_storage`: textures, with `storage/texture_storage`. **Done** (03e0a72): Godot's texture storage and its
      base, the textures whole with every default texture and Godot's format tables; Godot's `Ref<Image>` is a
      `Core::Image` value (D96); what calls a later part or checkpoint waits for it, named in place (D97); Godot's half
      floats and `rotate_90` come into Core (D98); the singleton is a storage over the device, the editor hint a setter
      (D99); a Godot bug the validation layer reports on wrapped native images is kept (D100).
   4. `texture_storage`: render targets. **Done** (1e21e81): Godot's render targets whole and its base's render target
      interface; the canvas's SDF waits for REN-7 and the back buffer's copy effects for checkpoint 5, named in place
      (D101); RenderSceneBuffersRD's MSAA helpers come forward (D102); the framebuffer cache is given to the storage
      (D103); the scene renderer frees what its users leave (D104).
   5. `material_storage` with `storage/material_storage`: shaders, materials, samplers, the global and instance shader
      uniforms (`instance_uniforms`), the shading language's three Variant helpers and the compiler's global shader
      uniform type on Runic's typed shader value, `variant_converters`. **Done** (c40efbe): Godot's
      Variant is a typed shader value (D105), Godot's Color the Renderer's (D106), `Vector4i` Math's `IVec4` (D107),
      `PropertyInfo` the shaders' (D108); no singletons (D109); the compiler reads the global uniforms' types from the
      storage it is given (D110); the texture blit comes forward from step 6 (D111); the scene path runs on the storage
      and Phase A's `MaterialShader` is gone (D112). A render graph bug of Godot's found by the new tests is fixed
      (P54).
   6. `mesh_storage` with `storage/mesh_storage` (the multimesh interpolation) and `rendering_server.cpp`'s surface
      packing; `storage_rd/utilities`. **Done** (434a668): Godot's mesh storage whole with its base but for the
      skeletons and mesh instances (checkpoint 6); the surface packing on typed arrays (D113); the transform interpolator
      in the Renderer (D114); the frame, motion vector and physics sources the program sets (D115); the RD utilities
      whole, a notifier's deferred call through the program's sink (D116); the scene path on the storage, Phase A's
      mesh storage gone. Four Godot bugs fixed (P57, P59 to P61), one kept (P58).
   7. `render_scene_buffers_rd`, `render_scene_data_rd`, `render_data_rd`, `render_buffer_custom_data_rd` and their
      bases. **Done** (f7ea4fc): Godot's render scene buffers whole with their configuration and the custom data's
      base, the VRS texture waiting for checkpoint 5; Godot's render scene data but for `update_ubo`, which comes with
      the scene renderer (D117), as `render_data_rd` and its base do (D118); the forward renderer's buffers are Godot's,
      configured as a viewport configures them (D119). One Godot bug fixed (P64), one kept (P65).

A function of these files that calls a later checkpoint's module comes with that checkpoint (copy effects: 5; lights
and the area light atlas: 3; fog and GI: 4; decals, particles, skeletons and texture streaming: 6; the canvas: REN-7),
as RunicDocs › Godot port map says of the shared files; the Renderer's `ARCHITECTURE.md` names each. Step 4 (the
shader side) is done in three commits: 61ced99 (Godot's CryptoCore in Core on Mbed TLS 4.1.2; D79, D80), f653f78
(`shader_rd` whole; D81 to D83) and e7b4661 (the shading language's editor side in development builds; D84 to D86,
P38, P39).
RunicDocs › Godot port map › "REN-6 · checkpoint 1" lists its Godot files (about 50,000 lines not yet ported), so
the checkpoint goes in seven steps, each read whole, built and checked on the three presets and committed on its own
(provisional split, Open items); the checkpoint's reference scenes and the comparison close it:

1. The device's common types: `rendering_device_commons`, `rendering_device_enums`.
2. The driver interface with the Vulkan driver whole (an interface method needs its driver in the same commit):
   `rendering_device_driver`, `rendering_context_driver`, `rendering_device_driver_vulkan`,
   `rendering_context_driver_vulkan`, `rendering_shader_container_vulkan`, `vulkan_hooks`, `godot_vulkan`.
3. The device whole: `rendering_device`, `rendering_device_graph`, `rendering_shader_container`,
   `rendering_shader_library`, `multi_uma_buffer`.
4. The shader side: `shader_rd`, `shader_include_db`, and what the shader language, compiler, preprocessor and types
   still miss (global shader uniforms, includes).
5. Storage: `texture_storage`, `material_storage`, `mesh_storage` (LODs and the shadow mesh from IMP-4, blend shapes,
   multimesh), `utilities`, `forward_id_storage`, `render_scene_buffers_rd`, `render_scene_data_rd`,
   the uniform-set, framebuffer and pipeline caches, `instance_uniforms`, the `storage/` bases.
6. The scene renderer: `renderer_scene_render(_rd)` (with `render_data_rd` and `storage/render_data`, D118, and
   `RenderSceneDataRD::update_ubo`, D117), the rest of `render_forward_clustered` and
   `scene_shader_forward_clustered`, `renderer_compositor(_rd)`, `renderer_viewport`, `scene/resources/material`, the
   remaining shaders (`best_fit_normal`, `samplers_inc`, `tex_blit`).
7. The checkpoint's reference scenes in Godot 4.8 (texture types and formats, materials; the meshes with LODs go to
   checkpoint 2's scenes, D145) and the comparison; the parity rows; the issue comment.

The first session (28 December 2026) is done: RunicDocs' `phase/b` was cut from `docs/godot-4.8-port` with the owner's
unpushed commits brought in (below), `checks.catalog_sync` passes, and the `debug` tests pass, 753 of 753, with the GPU and
the validation layer required (`programs.runic_editor_viewports` aside: see Open items).

## State

Status is Not started, In progress (with the step), Done, or Blocked (with the reason and the branch that holds the
work). Commits are the contract's and the code's.

| Slice | Package or checkpoint | Status | Commits |
| --- | --- | --- | --- |
| 14a · New Godot base | MATH-2 | Done | e0ba5f0 |
|  | REN-14 | Done | a6a8a40, 701bf0c |
|  | IMP-3 | Done | a59682d |
| | Slice check: seven presets, runnable result, note | Done | d48dd71 |
| 14b · The Godot port | IMP-4 | Done | 011df2a |
|  | REN-6 checkpoint 1 · Device, shaders and storage | Done in seven steps: steps 1 to 4 (the device's common types; the driver interface and the Vulkan driver whole, ray tracing included; the device and the graph whole, Godot's public API, the callers on it; the shader side: Godot's CryptoCore in Core on Mbed TLS 4.1.2, ShaderRD whole, the shading language's editor side in development builds); step 5 (storage) done in seven parts (the foundations; Godot's Image in Core and its decompressors; the texture storage's textures; its render targets; the material storage; the mesh storage, the surface packing and the utilities; the render scene buffers and data); step 6 (the scene renderer) done in six parts (the scene shader whole, on Godot's pipeline hash map; the scene renderer's interface and data, with Godot's environment, camera attributes and compositor storages; the forward renderer's geometry instances, pipelines compiled ahead, render lists and shadow passes; the frame: Godot's RD scene renderer, `_render_scene` and its passes, `update_ubo`, the tonemapper; the compositor and the viewports: the server's frame, the blits, the boot image, `draw_viewports`, the facade on them; Godot's material resources and the Shader resource); step 7 (the reference scenes and the comparison) done in three parts (the texture scene; the material scene; the checkpoint's last ten files checked whole, the preprocessor's conditions on Godot's Expression) | step 1: c77dc3e; step 2: 0d57f3b; step 3: 3e7d3e9; step 4: 61ced99, f653f78, e7b4661; step 5: 193e632 (1 of 7), 02e97d5 (2 of 7), 03e0a72 (3 of 7), 1e21e81 (4 of 7), c40efbe (5 of 7), 434a668 (6 of 7), f7ea4fc (7 of 7); step 6: ecbf548 (1 of 6), f089b82 (2 of 6), 11b3941 (3 of 6), 54f5c5b (4 of 6), 6109241 (5 of 6), 9f81f3e (6 of 6); step 7: 6044de8 (1 of 3), b30d84e (2 of 3), f92fc1b (3 of 3) |
|  | REN-6 checkpoint 2 · Scene culling | In progress in six steps: step 1 (the foundations: DynamicBVH, BinSortedArray, the culling's math bit for bit with Godot 4.8) done; step 2 (the occlusion culling whole, on Embree 4.4.0 and Core's pool) done; step 3 (the scene cull's state, on a pair of trees per render cell) done; step 4 (the light culler) next | fbfb742, c01e694, eb598da |
|  | REN-6 checkpoint 3 · Clusters, lights and shadows | Not started | |
|  | REN-6 checkpoint 4 · Sky, fog and GI | Not started | |
|  | REN-6 checkpoint 5 · Effects, antialiasing and upscaling | Not started | |
|  | REN-6 checkpoint 6 · Decals, particles, skeletons, trails, streaming | Not started | |
|  | REN-6 checkpoint 7 · Ubershaders and pipeline compiles | Not started | |
|  | TXT-1 | Not started | |
|  | REN-7 | Not started | |
|  | AUD-3 server and streams | Not started | |
|  | AUD-3 effects | Not started | |
|  | AUD-3 drivers | Not started | |
|  | ANIM-1 tracks and mixer | Not started | |
|  | ANIM-1 graph | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 15 · Scenarios | CLI-10 | Not started | |
|  | DEV-2 | Not started | |
|  | BUILD-3 | Not started | |
|  | APP-2 | Not started | |
|  | EDT-24 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 16 · Live inspection and editing | CORE-9 | Not started | |
|  | ECS-3 | Not started | |
|  | SIM-9 | Not started | |
|  | SIM-10 | Not started | |
|  | SIM-13 | Not started | |
|  | EDT-18 | Not started | |
|  | DEV-3 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 17 · Editor essentials | EDT-22 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 18 · Material editor | EDT-25 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 19 · UI layer | UI-1 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 20 · World UI | CORE-4 (its world anchors only, brought forward from slice 47) | Not started | |
|  | CLI-6 | Not started | |
|  | UI-2 | Not started | |
|  | UI-4 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 21 · Sound and music | AUD-1 | Not started | |
|  | AUD-2 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 22 · Meshes and terrain | REN-8 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |
| 23 · Animated characters | IMP-2 | Not started | |
|  | COOK-5 | Not started | |
|  | How the graph binds to the ECS: decided by the run and recorded (the owner's directive of 28 December 2026 replaced this stop) | Not started | |
|  | ANIM-2 | Not started | |
|  | CLI-5 | Not started | |
|  | REN-9 | Not started | |
|  | EDT-23 | Not started | |
| | Slice check: seven presets, runnable result, note | Not started | |

## Open items for the owner

Decisions the run takes alone are **provisional**: each says the alternative and what changing it later costs.

- **Godot parts no plan names (provisional, D8):** skeleton modifiers and IK, the interactive music streams, the
  randomizer and generator streams, Theora video. The owner's "100% of Godot" of 28 December 2026 answers the question
  RunicDocs › Godot parity table › Next to the ported modules left open: they are ported after ANIM-1, at the end of
  slice 14b, each with its port map rows added when it starts (about 20,000 more lines; Theora brings libtheora and
  libogg, which Godot uses). Leaving them out is the other way, against "100%".
- **One BVH pair per 64 m cell** could mean tens of thousands of trees at long draw distances. REN-6 checkpoint 2
  measures it against blocks of cells and keeps the faster one.
- **CORE-4 in slice 20:** CLI-6 needs its world anchors, and the plan has CORE-4 in slice 47. The run brings that part
  forward.
- **What came into `phase/b` on 28 December 2026 (provisional).** RunicDocs: the owner's unpushed local commits of 10 to
  18 December (the Engine and Game module tables, the Phase A order with CNT-1 in slice 9, EDT-3's Runic::Inspector, open
  core and the editor's look and usability rules); where they met the 26 December plan, its wording won (SDL3, ANIM-2).
  RunicEngine: the owner's requests of 18 December that were committed but not pushed: DEV-4's readable trace, `preview/`
  removed, SIM-1's pause and single steps, EDT-1's Inter and JetBrains Mono fonts with the tool strip and layout reset,
  and the RunicEditor's Play, Pause and Step. **Left out:** the re-plan of 18 December (RunicDocs `9ab1be6` on the
  owner's local `main`: Engine essentials first, with transport, replication and play from the editor in slices 18 to
  20) and the slice-number fixes that followed it (RunicEngine `2c89d99`, RunicGame `8d7556e`, RunicPlatform `49086cc`),
  because the 26 December plan replaces that order and this run follows it. If the owner still wants the server and
  clients in Phase B, the plan changes in RunicDocs first; the left-out commits stay on the local branches.
- **`programs.runic_editor_viewports` needs an unlocked desktop.** On 28 December the session was locked, so the
  compositor presented no frames to the editor's X11 window and the test timed out; it passed in Phase A. While
  presentation blocks, the editor also ignores SIGTERM (only SIGKILL stops it): to be looked at with the render thread.
- **The references' tools:** `setup.sh` reports Xvfb and lavapipe missing system-wide; the run uses the private copies
  Phase A unpacked and checked (`~/.cache/runic-xvfb`, `~/.cache/runic-lavapipe`), no sudo needed.
- **MATH-2 landed as one commit** (contract and code together; provisional): the package is small and its contract
  does not build without its code.
- **Godot's two patches to VMA are reproduced through VMA's public interface (provisional; decided by the run under the
  directive of 28 December 2026).** Third-party code is never edited, and Runic's VMA is the pinned 3.5.0 download.
  `vmaCalculateLazilyAllocatedBytes` (patch 0003) is the same sum from `vmaCalculateStatistics` and the memory types;
  the AMD integrated-GPU allocation count (patch 0004, GH-125146) is VMA built without its own count check
  (`VMA_DEBUG_DONT_EXCEED_MAX_MEMORY_ALLOCATION_COUNT 0`) and the driver's `vkAllocateMemory` and `vkFreeMemory` for VMA
  making the same check per device, skipped on integrated AMD GPUs as Godot does. Left out: Godot's patches applied at
  fetch time (edits third-party code), or nothing (integrated AMD GPUs would fail allocations past the driver's count).
  Changing it later touches `VulkanDriver.cpp` and `VulkanMemoryAllocator.cpp` only.
- **Godot 4.8's `num_scientific` (grisu2) is not taken (provisional).** Godot prints a shader's float constants with a
  third-party library new in 4.8; Runic's `ShaderStrings` already prints the shortest text that reads back as the same
  float (`std::format`). The two can differ in notation, never in value. Taking grisu2 later
  is one library and one function.
- **REN-14 landed as two commits** (provisional): the shaders, the scene data and the references, then the shader
  language, the device and the docs; each passes the debug tests on its own.
- **IMP-3 ported Godot's `Image::resize` whole (provisional)**, beyond the diff: 4.8's three compressors now resize a
  first level that is not whole blocks (nearest), and Phase A had no resize. Porting only the nearest filter would have
  been a stand-in. Undoing it is one file (`ImageResize.cpp`).
- **The texture import keeps Godot 4.8's defaults (provisional):** 4.8 adds `compress/high_quality_mode` (the ASTC
  profile) and `mipmaps/preserve_alpha_test_coverage` with its threshold; the `.runicmeta` has no such settings, so the
  Importer uses the automatic profile and keeps no coverage. Adding them is two `.runicmeta` fields (RunicDocs › Scenes,
  prefabs and the project file names the format).
- **The import cache's format is 2 (provisional):** 4.8's compressors write other bytes (BC1 and ETC1 no longer dither),
  so every asset imports again once.
- **IMP-4's "the renderer picks among them" is checked by REN-6 (provisional):** RunicDocs puts mesh LOD selection in
  `render_forward_clustered` (REN-6 checkpoint 1, checked in checkpoint 2), cooked meshes on the renderer's LODs in
  REN-8, and the LODs in client packages in COOK-4; the cooked mesh (`Assets`' `CookedMesh`, written by the Cooker)
  has no LODs yet, and one package writes one module. So IMP-4 is the Importer's half (LODs and shadow meshes in the
  import cache, bit for bit with Godot 4.8), and checkpoint 2's LOD check uses its levels. The other way is an
  interface change now: LODs and a shadow mesh in `CookedMesh` and the Cooker carrying them, before REN-6 reads them.
- **The mesh import keeps Godot 4.8's defaults (provisional):** LODs on, shadow meshes on, a 20° normal merge angle;
  the `.runicmeta` has no `generate_lods`, `create_shadow_meshes` or `normal_merge_angle` setting. Adding them is three
  `.runicmeta` fields, per file (Godot also has them per mesh).
- **Visual surfaces are imported as Godot imports them (provisional):** for its LODs to be Godot's, a visual surface
  is no longer welded (IMP-1 welded it; Godot's glTF import never welds), its vertices are in `optimize_indices`'
  order, and its normals are normalized again only when the node's transform turns them. Collision is unchanged (still
  welded and in cache order). Going back to the weld costs the bit-for-bit match.
- **`ImporterMesh.cpp` is built without floating-point contraction (provisional):** Godot's x86-64 build has no fused
  multiply-add; the references match with and without it (measured), so the flag only keeps the arithmetic Godot's by
  construction. Removing it is one line of the Importer's CMakeLists.txt.
- **The import cache's format is 3 (provisional):** meshes gained their LODs and shadow surfaces, so every asset
  imports again once.
- **REN-6 checkpoint 1 goes in seven steps (provisional):** the checkpoint is a commit with its reference in
  RunicDocs; its files are about 50,000 lines still to port, so each step (Next step's list) is its own commit that
  builds and passes, and the checkpoint's reference and comparison come in the last. One commit for the whole
  checkpoint is the other way; the steps can be squashed only by the owner (no force-push in a run).
- **Unbuilt work is a patch on `phase/b` (provisional):** RunicDocs › Continuous development puts work that does not
  build yet on a branch named after the package; the owner's rule of 28 December 2026 (three branches per repository)
  excludes that, and a commit that does not build would break the rule that every commit builds and passes. So the
  unfinished step is committed under `phase-b/wip-<package>/` (its new parts as files, its changes to existing files as
  one patch), which no build reads, and the step's own commit applies it and removes the folder.
- **REN-6 step 3's decisions (provisional; each in RunicDocs › Active development decisions, D50 to D78, with its
  alternatives and the cost of changing it):** Godot's
  grouped profiler zones run on Core's zones through a Renderer header (D60; Core's own macro is the other way, ten
  lines to move); the frame number Godot reads from its Engine singleton is given by the caller (D61; the device's own
  count is the other way, one line); Godot's uniform set cache, which the device's texture replacement calls, comes
  forward from step 5 into `Source/Storage/` and registers itself with its device instead of being a singleton (D62);
  Godot's hash helpers, `PagedAllocator` and `SpinLock` join Core beside RID, with tests (D59); a device made for a
  window is Godot's main instance (it logs the header, keeps the pipeline cache, cannot Submit), and the spec's
  `pipelineCachePath` is the folder Godot calls `user://vulkan/`, the file named as Godot names it (D64: Godot also
  requires the first device made; Runic has no singleton). Step 2's driver allocated its bookkeeping with new and
  delete where Godot uses a paged pool: step 3 puts Godot's pool back (D63). The callers outside the Renderer
  (DevOverlay, EditorUI, RunicClient, the RunicEditor) moved to Godot's API in the same step, so every commit builds
  (D65); the ImGui renderers draw an index array per command, freed at the next upload (D66); Phase A's handle pool
  stays in `Source/Storage/` for the storage's own records until steps 5 and 6 (D73); the default depth texture's
  value is Godot's `make_half_float(1.0f)` written as a constant until a port needs the conversion itself (D78); the
  graph keeps Runic's EDT-1 fix, since Godot 4.8 has the same gap and a test fails without it (D69).
- **A scan keeps Godot's license headers whole (provisional, D77):** step 3's new files had lost a line of the header
  (a template slip), step 2's had lost its closing line, and MATH-2's `Approx.hpp` carried another file's name; all
  are fixed, and `cmake/checks/GodotHeaderScan.cmake` (`checks.godot_header_broken`, `checks.repository_godot_headers`)
  now fails on a derived file whose header or line of origin is missing or changed. It accepts an origin line the
  formatter wrapped (P14: those are joined when their package next touches them). Removing it costs one script and
  two tests.
- **REN-6 step 4's decisions (provisional; each in RunicDocs › Active development decisions, D79 to D86, with its
  alternatives and the cost of changing it):** Godot's CryptoCore comes whole into Core on Mbed TLS 4.1.2, Godot 4.8's
  version (D79; Runic's own hash code is the other way, and the cache's names would rest on code no Godot test checks),
  initialized once by the entry point (D80; one class in `EntryPoint.cpp`); the engine's version and commit come from
  Core, written at every build (D81; Godot's own version as constants is the other way, one header and one target);
  ShaderRD is ported whole, with Godot's build script (`glsl_builders.py`) run when a shader is made and
  `GeneratedShaderRd` standing for the classes Godot's build generates, the device-free half (`ShaderTemplate`) shared
  with the bake tool, the groups compiled on the device's worker pool (D82; generated classes are the other way); Phase
  A's material compile is removed and the scene shader compiles through ShaderRD versions, with Runic's `#line`
  directives kept so GLSL errors name their file and line (D83); Godot's editor-only code (`TOOLS_ENABLED`: the
  preprocessor's editor entry, the code completion, `EditorLanguage`) compiles in development builds (D84; compiling it
  always is the other way, one condition in five files); a material's preprocessor error goes on to the parser, as in
  Godot's `Shader::set_code` (D85; Phase A's preprocessor message is the other way, a few lines in the facade's
  `CreateMaterialShader`); the completion in Runic types: the cursor and the call hint's marks are the byte 0xFF,
  an identifier's options come sorted by name, no Variant default value (D86; one header and one constant). The shader
  language's three Variant helpers (`constant_value_to_variant`, `get_default_datatype_value`,
  `uniform_to_property_info`) and the compiler's global shader uniform type read the material storage, so they come
  with it in step 5.
- **REN-6 step 5's decisions (provisional; each in RunicDocs › Active development decisions, D87 to D90, with its
  alternatives and the cost of changing it):** Godot's RenderingServer enums are public, with Godot's `RSE` macro as a
  namespace alias (D87; private in `Source/Storage/` is the other way, one include path in each user); Godot's storage
  bases stay interfaces the RD classes implement, filled as their parts come (D88; the RD classes alone is the other
  way, mechanical); the storage's singletons become the renderer context, a framebuffer cache entry names its cache,
  `PipelineCacheRd::Setup` takes the device (D89, RunicDocs' rule: no globals); step 5 goes in seven parts (D90; one
  commit is the other way, no cost).
- **REN-6 step 5, part 2's decisions (provisional; D91 to D95 in RunicDocs › Active development decisions):** Godot's
  Image moves from the Importer to Core, where Godot keeps it (D91; Assets or a copy in the Renderer are the other
  ways; moving back costs four files and their includes); Godot's decompressors are the Renderer's, and etcpak and
  astc-encoder ship (D92; in Core every server would link three codec libraries; moving costs three files and their
  links); Godot's codec hooks are a table the caller passes (D93; Godot's static pointers are globals; changing costs a
  parameter on three functions); Godot's own third-party files come as pinned files, a new `runic_fetch_files` (D94;
  etcpak's own decoders are not Godot's code; changing costs one recipe); third-party code compiles with warnings off,
  as Godot builds its thirdparty folder (D95; the flag on etcpak alone, or counting only Runic's warnings, are the
  other ways; changing costs one `if`).
- **REN-6 step 5, part 3's decisions (provisional; D96 to D100 in RunicDocs › Active development decisions):** Godot's
  `Ref<Image>` is a `Core::Image` value, a null one an empty image, and `_validate_texture_format` returns the image or
  the converted copy its caller holds (D96; `std::shared_ptr<Image>` is the other way, costing every signature of the
  storage); Godot's shared files are split by part, each deferred function named in place (D97; stubs that fail are
  the other way, one commit each later); Godot's half floats and `rotate_90` come into Core, replacing Core's rounding
  half floats (D98; private copies in the Renderer are the other way, two files); the singleton is a storage built over
  the device, `Engine::is_editor_hint()` its `SetEditorHint`, and the facade makes textures as Godot's RenderingServer
  does (D99; a process-wide editor flag in Core is the other way, one setter); Godot's Vulkan driver hands an sRGB view
  over a wrapped native image an image view usage of 0, a validation error, kept as Godot's bug (D100; recording the
  RD usage in `texture_create_from_extension` is the fix, one function and a test).
- **REN-6 step 5, part 4's decisions (provisional; D101 to D104 in RunicDocs › Active development decisions):** the
  render targets' SDF waits for the canvas's SDF shader (REN-7) and their back buffer's copy, clear and mipmaps for the
  copy effects (checkpoint 5), each named in place (D101; bringing `canvas_sdf.glsl` forward is the other way, a shader
  with no caller until REN-7); RenderSceneBuffersRD's MSAA helpers come forward into part 7's file (D102; helpers in
  the texture storage are the other way, moved again in part 7); the framebuffer cache is given to the storage, which
  the scene renderer builds after it (D103; a cache of the storage's own is the other way, two framebuffers of the same
  textures; changing costs a constructor parameter); the scene renderer frees the textures and render targets its users
  leave, after the materials and before the storage (D104; Godot's way, leaks reported at exit, is the other; changing
  costs one member).
- **REN-6 step 5, part 5's decisions (provisional; D105 to D112 in RunicDocs › Active development decisions):** Godot's
  Variant is `ShaderValue`, a typed shader value with Godot's whole type list (D105; Phase A's `std::variant` or a whole
  Variant are the other ways; changing costs the parameter API's type); Godot's Color is the Renderer's public type
  where a value tells a color from a vector, and the device and texture storage keep `Math::Vec4` (D106; converting
  them now is the other way, a mechanical signature change); Godot's `Vector4i` is Math's `IVec4`, a change outside the
  module (D107); `PropertyInfo` lives with the shaders, without Godot's Dictionary and GDExtension parts (D108); no
  singletons: the request functions are `std::function`s, the storage is built over the device and the texture
  storage with Godot's settings as values, the editor hint a setter, the instance uniforms take the storage per call
  (D109; Godot's globals are against RunicDocs' rule); the compiler reads the global uniforms' types from the storage
  it is given, only with the editor hint (D110; an editor flag in the compile info is the other way, one field); the
  texture blit (`tex_blit.glsl`, its shader, default material, the drawable blit, the canvas texture info) comes
  forward from step 6, with its time from a source the compositor gives (D111; leaving the blit to step 6 is the other
  way, the texture blit shader data with no shader until then); the scene path runs on the storage, the facade is
  Godot's `Shader` resource, `SetMaterialParameter` takes the uniform's property type (a `source_color` uniform takes a
  `Color`), and Phase A's `MaterialShader` is gone (D112; keeping Phase A's path beside the storage is the other way,
  two material systems until step 6).
- **REN-6 step 5, part 6's decisions (provisional; D113 to D116 in RunicDocs › Active development decisions):** Godot's
  surface Array of Variants is `SurfaceArrays`, a typed variant per mesh array, with the packing as functions over the
  storage (D113; Godot's whole Variant, or one typed vector per array, are the other ways; changing costs the
  functions' parameter types); Godot's transform interpolator and the core math it reads sit in the Renderer, its one
  caller (D114; Math, where Godot keeps them, is the other way, a change outside the package; changing costs moving
  two files); the frame number, the motion vector counts, the physics frame and its fraction are sources the program
  sets, at Godot's initial values until the compositor and the main loop come (D115; Godot's singletons are against
  RunicDocs' rule, values per call change every multimesh setter; changing costs four setters); a visibility
  notifier's deferred call goes through a sink the program sets, at once without one (D116; a queue of the utilities'
  own is the other way; changing costs one setter).
- **REN-6 step 5, part 7's decisions (provisional; D117 to D119 in RunicDocs › Active development decisions):**
  `RenderSceneDataRD::update_ubo` comes with the scene renderer in step 6, since it reads the scene renderer, the
  environment, the sky, the light storage and the camera attributes; the forward renderer keeps its fill until then
  (D117; an interface of what it reads, or sources as D115, are the other ways, a design Godot does not have; changing
  costs moving one function); `render_data_rd` and `storage/render_data` go to step 6, their fields being the scene
  renderer's nested types and the cull's (D118; forward declarations cannot name nested types; changing costs moving
  two small files); the forward renderer's per-target buffers are a `RenderSceneBuffersRD`, made as
  `render_buffers_create` makes them and configured as a viewport configures them, so its depth is Godot's D32 with
  stencil, or D24 with stencil (D119; keeping Phase A's textures until step 6 is the other way, two buffer systems for
  a step; changing costs one function).
- **REN-6 step 6's split and part 1's decision (provisional; D120 and D121 in RunicDocs › Active development
  decisions):** step 6 goes in four parts, from the bottom up as step 5 did: the scene shader, the scene renderer, the
  compositor and the viewport, the material resources (D120; one commit for about 19,200 lines, or Godot's files in
  another order, are the other ways; changing costs nothing until a part is committed); Godot's pipeline hash map comes
  forward from checkpoint 7 with the scene shader that holds its pipelines in one, its compilations as jobs on the
  device's worker pool, Godot's task priorities dropped (Core's pool has none) and a finished task waited for before it
  is freed (D121, P68; keeping Phase A's map of pipelines until checkpoint 7 is the other way, two caches and part 1
  not Godot's whole file; changing costs moving one file).
- **Slices 15 and 16 before slice 17 (provisional, D122):** the owner's word of 29 December named the port and slices 17
  to 20 for the review; the run does slices 15 and 16 in their place, since "up to World UI" from where it stands
  includes them and the state table orders them so. Skipping them is the other way; changing costs only their order,
  until they start.
- **A pass's instances in Godot's dynamic buffer before part 2 (provisional, D123):** Godot's scene shader declares the
  instances (set 1, binding 2) a dynamic storage buffer, which a uniform set must bind as one. Each of Phase A's passes
  (depth, opaque and alpha, one per shadow) holds its instances as Godot's `SceneState` holds a render list's: a
  `MultiUmaBuffer<1>`, grown as `grow_instance_buffer` grows it (a power of two, 4,096 instances at least), mapped,
  written and flushed as `_fill_instance_data` does, bound with Godot's fallback when it is empty; part 3 (D125's
  numbering) brings `SceneState` whole in their place. A plain storage buffer would need Godot's shader changed; Phase A's buffers made
  dynamic and persistent would be mapped twice when two render targets draw in a frame, which the driver refuses.
  Changing it costs part 3's `SceneState`, which replaces it anyway. **Closed by part 3** (11b3941): Godot's
  `SceneState` holds a render list's instances.
- **No device has a worker pool yet (provisional, D124):** the programs (RunicClient's scene layer, the editor's UI
  layer) and the tests make their devices without one, so ShaderRD's variants and the pipeline hash map's pipelines
  compile on the calling thread, where Godot's compile on its worker thread pool. Part 1 makes it show: the base group
  compiles eight variants per material where Phase A compiled two, so a scene shader starts in 3.2 s in a debug build
  (0.8 s before) and the Renderer's debug tests take 232 s (73 s). The programs give their devices Core's worker pool
  when they move onto Godot's compositor (part 5, D125's numbering), and the tests then too. Giving them one now is the other way (a
  pool in two layers outside the Renderer and in the test support before the compositor decides who owns it); changing
  it costs a field of the device's spec in each.
- **Step 6's scene renderer in three parts (provisional, D125):** read whole, Godot's scene renderer is about 10,000
  lines, with the three storages D126 brings 11,900, so step 6 goes in six parts: the interface and data (no GPU code),
  the forward renderer's instances, pipelines and lists (Phase A's passes drawing Godot's lists), the frame (Phase A's
  frame giving way), then the compositor and viewport and the material resources. One commit for the scene renderer,
  or a cut by Godot's files (the RD base apart from the forward renderer, which cannot be built without it), are the
  other ways; changing costs nothing until a part is committed.
- **The scene renderer's data storages come forward (provisional, D126):** `renderer_scene_render` holds Godot's
  environment and compositor storages as members and forwards 128 calls to them, and `update_ubo`, `render_scene` and
  `_render_scene` read the camera attributes; the three are data with no GPU code (1,889 lines), so they come forward
  from checkpoints 4 and 5, and the interface, `update_ubo` and the frame are ported whole. What reads them on the GPU
  (sky, fog, GI, the screen-space effects, the compositor effects' callbacks, depth of field, auto exposure) stays in
  its checkpoint. Phase A's environment (a background color, an ambient light, the tonemapper's exposure and white)
  becomes an environment of the storage in part 4, when `update_ubo`, the first code that reads it, comes. Stand-ins
  reading Phase A's environment where Godot reads the storage are the other way (the interface, `update_ubo` and the
  frame then not whole); changing costs moving three files back.
- **The forward renderer without Godot's singletons (provisional, D127):** Godot's geometry instances reach their
  renderer through `RenderForwardClustered::get_singleton()`, and the renderer reads the rasterizer's frame number and
  calls the rendering server's `redraw_request` through theirs. Here each geometry instance holds the renderer that
  made it, and the frame number and the redraw request are a source and a sink the renderer is given; until the
  compositor gives them (part 5), the frame number is `kInitialFrameNumber` (1) and no one hears a redraw request.
  Global pointers as Godot's singletons are the other way (Runic has none, D58); changing it costs the instance's field
  and the two setters.
- **Format functions brought forward (provisional, D128):** the pipelines part 3 compiles ahead name the framebuffer
  formats of the passes they draw into, which Godot reads from the light storage's static functions (the reflection
  probes, the shadow atlas, the shadow cubemaps) and `RenderBufferDataForwardClustered`'s (specular, normal and
  roughness, VoxelGI); those statics come forward (`Storage/LightStorage`), and the rest of both stays in checkpoint 3
  and part 4. Phase A's format constants in their place are the other way (the compilation then not Godot's); changing
  costs moving the statics back.
- **Phase A's frame through Godot's lists (provisional, D129):** until part 4 ports `_render_scene`, Phase A's frame
  draws Godot's lists in Godot's order: the scene renderer keeps a geometry instance per instance (set up as
  `instance_set_base` sets one up, freed before its mesh), the cull hands those over, the debug layers draw through
  pooled geometry instances (the overlay batch's priority on its material); the shadows clear the atlas once and
  append each split, as `_pre_opaque_render` does; the counts are Godot's render info (a draw call per repeat run, a
  shadow caster per instance where Phase A counted surfaces). Phase A's passes kept beside Godot's lists for a part are
  the other way (two draw paths); changing costs part 4's `_render_scene`, which replaces it anyway.
- **Tests through a friend (provisional, D130):** Godot keeps the forward renderer's instances, lists and shadow passes
  private and gives them no reader; the tests reach them through `RenderForwardClusteredTestAccess`, a struct the
  renderer names a friend and the tests define. Public accessors made for the tests are the other way; changing costs
  the friend line and the tests' reads.
- **Godot's slip kept (P73):** `RenderSceneDataRD::update_ubo` writes the previous frame's per-view projections from
  this frame's `view_projection[v]` (`render_scene_data_rd.cpp`, line 298), where `prev_view_projection` is meant; it
  shows only with several views (XR, excluded) and is ported as is, with `update_ubo` whole in part 4.
- **The interface's later-module calls go until their modules come (provisional, D131):** Godot's
  `RendererSceneRender` declares 32 calls whose whole body, in `RendererSceneRenderRD` and the forward renderer, is a
  later module's (SDFGI's update and pending regions and debug probe, the skies, the SSR half size, the SSAO and SSIL
  quality, the SDFGI ray count and frames, fog volume and VoxelGI instances, the particle collider heightfield, GI's
  half resolution, sub-surface scattering's quality and scale, the area light atlas bake). They leave the interface
  until their modules come (checkpoints 3 to 6), named in place, as what calls them does. Empty overrides kept in the
  interface are the other way (stand-ins, not a port); changing costs the 32 declarations, which each module adds back
  anyway.
- **Godot's tonemapper comes forward (provisional, D132):** part 4's plan kept Phase A's tonemapper until checkpoint
  5; `_render_buffers_post_process_and_tonemap` calls Godot's `ToneMapper`, which needs no other effect, so it comes now
  whole (`effects/tone_mapper.h`, `.cpp`): its four variants that are not multiview are baked, the multiview ones
  disabled as Godot disables them without XR. Phase A's tonemapper for one more checkpoint is the other way (a
  stand-in where the port can be whole); changing costs moving the files back to checkpoint 5.
- **Godot's index check (provisional, D133):** `ERR_FAIL_INDEX_MSG` joins the error checks
  (`RUNIC_ERR_FAIL_INDEX_MSG`), which the soft shadow filters' setters use. The check written out where it is used is
  the other way; changing costs the macro's uses.
- **Godot's LTC tables written at build time (provisional, D134):** `_update_render_base_uniform_set` uploads Godot's
  two lookup tables of the area lights, which Godot's build writes into `ltc_lut.gen.h` with `make_ltc_lut.py`. The two
  `.dds` files are copied unchanged (`Source/Storage/Ltc/`, their README the line of origin; Godot's `COPYRIGHT.txt`
  names no other license for them), and `Bake/MakeLtcLut.cmake` writes the header when the module builds, as the
  script does. A generated header committed (about 650 KB of text), Python at build time or the files read at run
  time are the other ways; changing costs the CMake rule.
- **The scene renderer stands for the viewport until part 5 (provisional, D135):** Godot's viewport keeps a render
  target's 3D buffers and configures them, `render_camera` builds the camera data, and a viewport shows its render
  target's texture (`render_target_get_texture`, whose view reads the alpha as one). Until `RendererViewport` comes
  (part 5), `SceneRenderer` does those, with Godot's header on the lines that do (`renderer_viewport.cpp`,
  `renderer_scene_cull.cpp`); the previous frame's camera is this frame's, and no viewport counts motion vectors. As in
  Godot, the opaque pass clears the alpha to 0 behind the scene, so the first lit scene's test reads the image as
  Godot's capture does (RGB8 for a target that is not transparent). The buffers kept in the forward renderer (Phase
  A's place) are the other way, not Godot's; changing costs moving them back, and part 5 moves them into the viewport
  anyway. **Replaced in part 5** by Godot's viewports and D136 to D140.
- **The viewports reach the scene cull through calls the server gives (provisional, D136):** Godot's `RendererViewport`
  calls `RSG::scene` (the RenderingMethod, `RendererSceneCull`: is a camera, is a scenario, the scenario's environment
  and visibility mask, `render_empty_scene`, `render_camera`). Runic has no singletons (D58): the viewports hold
  `RenderingMethodCalls` the server sets, and a call not given is the cull's "nothing there". Until the scene cull
  comes (checkpoint 2) the facade gives them: a camera per viewport, one scenario holding the facade's environment, and
  `render_camera` with Phase A's cull and Godot's camera data (no TAA jitter: the facade's viewports have no TAA). An
  interface class with a stand-in cull behind it is the other way (a second cull to replace); changing costs the
  viewports' six calls.
- **Godot's compositor makes and owns the storages and the scene renderer (provisional, D137):** as
  `RendererCompositorRD`'s constructor does: the caches, the storages, the utilities, the texture blit shader, the
  scene shader and the forward renderer; the camera attributes stay the server's (the facade's), as Godot's
  `RSG::camera_attributes`. `Create` and `Initialize` report what the device refused (Godot prints it and goes on), and
  the shader cache's folder is the device spec's `shaderCachePath` (Godot's `user://` cache; empty: none). GL's
  `create`, `make_current` and `is_viable` are the Compatibility renderer's (excluded). The facade making the storages
  itself, as before, is the other way (not Godot's ownership); changing costs the facade's `Create`.
- **Godot's blit replaces Phase A's ScreenBlit (provisional, D138):** `blit_render_targets_to_screen` whole (the lens
  distortion, the screen's rotation, sRGB and debanding, the HDR reference multiplier and output range), sampling
  `render_target_get_rd_texture` as Godot's does. `BlitRenderTargetsToScreenList` is Runic's: the same blits into a
  list the caller opened and ends, so the debug overlay and the editor draw after them, as `BlitRenderTargetToScreen`
  offers. ScreenBlit's `Forget` goes: Godot drops a target's uniform set through the dependency cascade. An overlay in
  a second list is the other way (a second render pass per frame); changing costs the list variant.
- **The facade is the rendering server's front (provisional, D139):** `SceneRenderer::Create` makes the server's parts
  in `_init`'s order and sets Main's default clear color (0.3 grey); a render target is a viewport (its RID the
  target's id) with its camera, drawn once by `Render` (`VIEWPORT_UPDATE_ONCE`, then `draw_viewports` without a
  swap), so a target of a pixel is not drawn, as in Godot; `BeginFrame` and `EndFrame` are `_draw`'s `begin_frame`
  (with the timestamps' frame begin) and `end_frame`: RunicClient calls both, the RunicEditor `BeginFrame` (EditorUI
  swaps). The facade frees its viewports, then the viewports, then the compositor (Godot finalizes the compositor
  first; Runic's viewports free their render targets in the texture storage the compositor owns). The programs keeping
  the device's `SwapBuffers` is the other way (no frame clock for the scene renderer); changing costs the two programs'
  calls.
- **What the viewports wait for (provisional, D140):** the occlusion culling's buffers (checkpoint 2; Godot's base
  occlusion cull keeps none, so the settings are kept and the sizing is named in place in `_draw_3d`), the shadow atlas
  (checkpoint 3; its size is kept), the canvases with their 2D lights, SDF and layers (REN-7; until then Godot's path
  without a canvas, which marks the SDF off). `viewport_set_use_xr` and the canvas calls are left out, as are
  `viewport_set_positional_shadow_atlas_quadrant_subdivision` and `viewport_set_occlusion_culling_build_quality`, whose
  whole bodies are the light storage's and the occlusion culling's (D131); `viewport_set_vflip` and
  `_resize_occlusion_culling_buffer` are declared by Godot and never defined (P85). Godot's `WARN_PRINT_ONCE` statics
  are flags per viewport object. Stand-ins for the buffers or the atlas are the other way (code checkpoints 2 and 3
  would replace); changing costs nothing now, as those checkpoints fill the named places.
- **Godot's material resources come whole, with the Shader resource (provisional, D141):** `material.h` and `.cpp` whole
  as `Scene/Material` (Material, ShaderMaterial, BaseMaterial3D, StandardMaterial3D, ORMMaterial3D, PlaceholderMaterial)
  and the Shader resource ShaderMaterial draws with as `Scene/Shader` (found on the way, given a port map row).
  ShaderInclude is not a class: the include loader the caller gives resolves an `#include`, the Shader resource keeps
  the paths its code includes and `DependencyChanged` compiles it again, as a ShaderInclude's changed signal does.
  `_mark_initialized` (REN-7), texture streaming (checkpoint 6) and the editor's calls (slice 18) are named in place;
  what Godot keeps while `DISABLE_DEPRECATED` is off is kept; the NOTE line names RunicEngine and its version.
  BaseMaterial3D alone is the other way (not one to one); changing the NOTE line costs one format string.
- **The scene resources' server and BaseMaterial3D's shared state (provisional, D142):** the resources are given a
  `ResourceServer` (the material and texture storages, the utilities, the include loader, the editor hint and the
  physical light units) instead of Godot's singleton, and BaseMaterial3D's statics are its `Shared`, one per renderer
  (`init_shaders` and `finish_shaders`); the facade makes both and calls `FlushChanges` as each frame begins (Godot's
  scene tree calls `flush_changes` when idle). Process-wide statics are the other way (two renderers would share shaders
  of another device); changing costs the constructors' first argument and the facade's two members.
- **Godot's object model on property tables (provisional, D143):** `Ref<Material>` and `Ref<Shader>` are
  `std::shared_ptr`s, a `Ref<Texture2D>` the texture storage's RID; ClassDB's registration is each class's property
  table, which `Set`, `Get` and `GetPropertyList` read in the order Godot's Object reads its class's, with
  `VariantCasterAndValidate`'s checks; `emit_changed` and `notify_property_list_changed` are revisions; the meta
  `_stencil_owned` is a field; an object property is listed and set only by its typed function. A generic Object and
  ClassDB is the other way (a reflection system the Engine does not have); changing costs the generated tables and the
  three functions that read them.
- **The debug layer's materials are StandardMaterial3Ds (provisional, D144):** made as
  `EditorNode3DGizmoPlugin::create_material` makes a gizmo's (unshaded, alpha blending, both faces, no fog, the sRGB
  vertex color as albedo), the text's with the font as its albedo texture; the layer keeps REN-4's priorities (0 and 1)
  and its overlay's alpha blending without the depth test, where Godot's selected on-top gizmo is opaque at the highest
  priority. The hand-copied shader code is gone (P89). Keeping it is the other way (two copies of the generator's
  output); changing costs the layer's `MakeGizmoMaterial`.
- **Step 7 in three parts; the meshes with LODs in checkpoint 2 (provisional, D145):** the texture scene, the material
  scene, then the parity rows and the issue. RunicDocs' port map checks the mesh LOD selection with checkpoint 2's
  scenes (its section on checkpoint 2, Scene culling: "ported and checked here"), where the facade's meshes take their
  LODs; step 7's first wording had a LOD scene here. A LOD scene in checkpoint 1 is the other way (one more scene and
  the facade's LODs a checkpoint earlier); changing costs nothing ported.
- **The facade's layered and 3D textures (provisional, D146):** `CreateTextureLayered` and `CreateTexture3D`, Godot's
  `texture_2d_layered_create` and `texture_3d_create`, with handles a `ShaderValue` takes as their RIDs, for the texture
  scene's types. A texture made from a Godot resource (an ImageTexture3D, a Cubemap) in the facade is the other way,
  which the facade does not have; changing costs the two functions.
- **The facade's StandardMaterial3D and ORMMaterial3D by property name (provisional, D148):**
  `CreateStandardMaterial3D`, `CreateOrmMaterial3D` and `SetMaterialProperty` (Godot's `Object::set` by the inspector's
  name, with its argument checks); the renderer owns them, and a change waits for `BeginFrame` (Godot's `flush_changes`)
  or for a mesh or an instance given the material (`get_rid`). Typed setters for each property are the other way (some
  160 functions; the material editor goes by name anyway); changing costs the three functions.
- **The meshes' vertex colors and second UVs after the material (provisional, D149):** `MeshSurfaceData::colors` and
  `uv2s` come after `material`, so the fields before keep their places; the positional initializers give them
  (RunicClient's debug scene among them, a program). Godot's array order (the colors before the UVs) is the other way,
  which would move `material` and every initializer; changing costs those initializers.
- **One include loader per renderer (provisional, D150):** `SetShaderIncludeLoader` gives the renderer the loader the
  preprocessor and the Shader resources read, as Godot's ResourceLoader serves every shader. A loader in each
  `MaterialShaderSource` is the other way (each caller passing the same one); changing costs the setter and the source's
  field.
- **What the material scene leaves out (provisional, D151):** refraction and proximity fade (the screen and depth
  textures) and subsurface scattering come with later checkpoints' scenes; alpha antialiasing needs MSAA, and
  anisotropic filtering is the device's own, so neither can match an image from another device; point size and particle
  trails need points and particles, which the facade's meshes do not draw. Each comes in the scene of the checkpoint
  that brings it; changing costs a cell each.
- **The checkpoint's last ten files checked in part 3 (provisional, D152):** the seven GLSL files, `shader_types`,
  `shader_warnings` and `shader_expression`, which Phase A ported and slice 14a moved to 4.8 and no step had checked
  whole, are compared with Godot 4.8's in step 7's part 3, before the checkpoint closes. Closing the checkpoint with
  them as Phase A left them is the other way; changing costs nothing (an order of work).
- **What of Godot's Expression the shader conditions take (provisional, D153):** Godot's parser and execution where
  ShaderExpression's tokens reach them, with `Variant::evaluate`'s rows for nil, booleans and integers; Expression's
  own tokenizer and the dictionaries, arrays, constructors, built-in function calls, indexing and member access only it
  makes, and the operators' rows for texts and Godot's other types, are left out: they serve the scripts' Expression
  class and need Godot's whole Variant and Object, which the Engine does not have. Every condition a shader can write
  is evaluated as Godot evaluates it. Godot's Expression whole on a Variant ported for it is the other way; changing
  costs those parts, Godot's Variant first.
- **The shader conditions' identifiers are ASCII (provisional, D154):** the module's rule for shader text; Godot reads a
  Unicode identifier, which then fails to execute, so both refuse such a condition, with another message. Godot's XID
  tables and UTF-8 decoding are the other way; changing costs the two character tests, with the tables.
- **Godot's undefined integer arithmetic as x86-64 gives it (provisional, D155):** a 64-bit overflow wraps, a shift
  count is taken modulo 64 and a power past int64's range converts to the smallest value, as Godot's x86-64 builds do
  (`(1 << 64) == 1` holds in Godot's binary). Refusing such a condition is the other way (a difference from Godot);
  changing costs three helpers.
- **Checkpoint 2 in six steps (provisional, D156):** the foundations, the light culler, the occlusion culling, the scene
  cull's state, its frame, then the reference scenes and the measurements, each read whole, built, checked and
  committed on its own, as checkpoint 1's steps were: the scene cull calls the light culler and the occlusion culler,
  so they come first, and its 6,005 lines split where Godot's file does, between what changes the scene and what draws
  a frame. One commit for the checkpoint is the other way; changing costs nothing (an order of work).
- **Godot's arithmetic in the Renderer (provisional, D157):** the Renderer and its tests build with `-ffp-contract=off`,
  as Godot builds all its code, and SceneMath keeps Godot's steps in double, its float factors, its normalization by a
  division, the order of its operations and its signed zeros, so the culling's math gives Godot 4.8's bits (133 cases
  from its binary). Keeping the compilers' fused multiply-adds and comparing within a few units in the last place is the
  other way, and building the whole Engine without them a third (the owner's and RunicDocs' choice); changing costs one
  compile option and the reference test's tolerance.
- **The light culler after the scene cull's state (provisional, D158):** Godot's `rendering_light_culler` includes
  `renderer_scene_cull.h` and works on its `Instance` and `InstanceBounds` (a light's base and transform, an instance's
  transformed box, the bounds the cull keeps), so it cannot be ported before them, while the occlusion culling needs
  nothing of the scene cull. Step 2 is the occlusion culling, step 3 the scene cull's state, step 4 the light culler,
  step 5 the frame. Stand-in types for the light culler in step 2 are the other way (not Godot's file as it is);
  changing costs nothing (an order of work).
- **Embree's threads on Core's pool (provisional, D159):** Godot's commit thread calls `rtcCommitScene`, whose build
  runs on Embree's own threads (the processors but two); here jobs of Core's pool join the build (`rtcJoinCommitScene`),
  as many as Embree's device has threads and the pool has threads besides the driving one, and the scenario reads the
  jobs' group where Godot reads `commit_done`; without a pool, or with a pool of one worker, the build runs at once on
  the calling thread. RunicDocs' one worker pool (Core's pool runs culling and command recording; no second pool
  competing for cores) rules out Embree's threads. The other ways: one job and a single-threaded build (`threads=1`); a
  kind of job the driving thread never runs while it waits for other work (Core's interface, reported rather than
  changed); a build the frame waits for. A build holds those workers, and a commit job the driving thread runs while
  waiting for other work makes it wait for the build: step 6 measures scenes whose occluders move. Changing it is one
  function.
- **Flush-to-zero where Godot sets it (provisional, P103):** Godot's `_init_embree` turns flush-to-zero and
  denormals-are-zero on for the thread that first builds a scene (the device's thread) and leaves them on; ported as
  Godot does, so on the client that thread's other work gets zero where a denormal result was. Saving and restoring the
  control word around Embree's calls is the other way; changing it costs a guard in two functions.
- **A pair of trees per cell (provisional, D160):** RunicDocs › Godot-derived code › Culling per cell keeps Godot's
  DynamicBVH with one pair per cell and positions local to it, and leaves open how a shape finds the cells. Here a shape
  given in one cell's space visits, once each, the cells around it, as far as a leaf reaches past its own cell before it
  counts as far-reaching (one cell), looked up in the scenario's map (or the cells with leaves walked when they are
  fewer), then every cell with a far-reaching leaf; the convex query walks the cells with leaves (a convex shape may be
  open); the flat arrays stay one per scenario, each entry naming its leaf's cell. The other ways: Godot's one pair per
  scenario (32-bit positions, against RunicDocs), flat arrays per cell, every cell's root tested by each query, a reach
  of half a cell (8 lookups instead of 27, but every light over 32 m across becomes far-reaching), levels of cells, the
  cells' coordinates in the arrays. Changing it is the cells' section of the scene cull, and the reach one constant;
  step 6's measurement (one tree pair per cell, above) may change the cell a tree covers.
- **Occluders in one float space (provisional, D161):** Godot's occlusion culling keeps a scenario's occluders in one
  float scene, so an occluder's transform reaches it with its cell's corner added in double (a float's step is 1 mm at
  8 km, 4 mm at 32 km); step 5 gives it the camera in the same space. The other way is an origin per scenario near the
  camera, the scene placed again when the camera goes far. Changing it is one function and the camera's.
- **The trees' optimization in turns (provisional, D162):** Godot gives each of a scenario's two trees 10 incremental
  passes a frame; here they go to one cell's pair a frame, the cells taking turns. Every cell's passes each frame would
  cost about 36 ms a frame over a world 10 km across (24,000 cells). The other way is the cells changed since their turn
  first. Changing it is one function; step 6 measures it.
- **Reported to Math (REN-6 checkpoint 2, step 1):** `AABB::Grown` adds the amount to the size twice (two roundings)
  where Godot's `grow_by` adds twice the amount; `Basis::Orthonormalized` and the normalizations use GLM's inverse
  square root where Godot divides by the length; `Basis::Inverse` lacks Godot's check of a zero determinant; Math builds
  with fused multiply-adds. They are Math's to change (its package); the Renderer's SceneMath has Godot's own of each
  the culling calls meanwhile.
- Phase A's own open items stay in [phase-a/README.md](../phase-a/README.md).

## Measurements

| What | Before | After | Godot 4.8 | Machine |
| --- | --- | --- | --- | --- |
| First lit scene: Godot 4.8's image against the 4.7.2 reference | — | 100% of the pixels within 8/255 (largest difference 4), 79.5% identical | — | lavapipe, 26 December 2026 |
| First lit scene: Runic against Godot 4.8's image (REN-14) | 100% within 8/255 against 4.7.2's | 100.000% within 8/255, largest difference 1/255 | the reference | lavapipe, 28 December 2026 |
| The same on a GPU | 99.997% against 4.7.2's | 99.997% within 8/255 | the reference (rendered on lavapipe) | NVIDIA, 28 December 2026 |
| Importing the test project again (IMP-3; its glTF and the Importer's three test images) | 4 imported | 4 imported (the cache's format 2); the mesh and the DXT5 texture the same bytes, the two DXT1 textures changed (no dithering) | — | 28 December 2026 |
| Mesh LODs at import (IMP-4), against Godot 4.8's `generate_lods` and its scene import | none | eleven reference meshes: every level bit for bit (4 to 7 each); a glb's import: vertices, indices, LODs and shadow mesh equal to Godot's (WobblySphere 4 levels, HardBox 3) | the reference | 28 December 2026 |
| Device common types (REN-6 checkpoint 1, step 1): formats and their size queries | 23 formats | Godot's 232, every size, block, mipmap, depth and plane query equal to Godot's table; 781 tests on debug, ci-gcc and ci-clang | the reference (its source tables) | 28 December 2026 |
| The device and the graph whole (REN-6 checkpoint 1, step 3) | Phase A's device and graph: 3,907 lines from parts of Godot 4.7.2 | Godot 4.8's `rendering_device` (12,650 lines) and `rendering_device_graph` (3,853) ported whole: 18,278 lines with the public API and its forwards; 803 tests on debug, ci-gcc and ci-clang, the GPU and the validation layer required; the first lit scene 99.997% within 8/255 | the reference | Intel (Mesa), 28 December 2026 |
| A scene shader's start, debug build (REN-6 checkpoint 1, step 6, part 1) | 0.8 s: Phase A's two variants per material, two materials | 3.2 s: Godot's eight base variants per material, three materials, on one thread (D124); the Renderer's debug tests 232 s for 227 tests (73 s for 215) | the base group compiled on its worker thread pool | NVIDIA, 29 December 2026 |
| The first lit scene through Godot's render lists (REN-6 checkpoint 1, step 6, part 3) | 99.997% within 8/255 (Phase A's passes) | 99.997% within 8/255, largest difference 100/255; the Renderer's debug tests 256 s for 253 tests | the reference | NVIDIA, 29 December 2026 |
| The first lit scene on Godot's frame (REN-6 checkpoint 1, step 6, part 4) | 99.997% within 8/255 (Godot's lists, Phase A's frame) | 99.997% within 8/255, largest difference 100/255; the Renderer's debug tests 304 s for 266 tests | the reference | NVIDIA, 30 December 2026 |
| The first lit scene through Godot's viewport (REN-6 checkpoint 1, step 6, part 5) | 99.997% within 8/255 (the facade standing for the viewport) | 99.997% within 8/255, largest difference 100/255; the Renderer's debug tests 313 s for 284 tests | the reference | NVIDIA, 30 December 2026 |
| Godot's material resources against Godot 4.8 (REN-6 checkpoint 1, step 6, part 6) | the debug layer's two hand-copied shaders | 52 of 52 configurations: the shader (the NOTE line aside), every parameter's value, the property list and the next pass equal, each shader compiled by the scene shader; the ShaderMaterial's 16 properties, values and revert values equal; the Renderer's debug tests 316 s for 294 tests | the reference | NVIDIA, 30 December 2026 |
| REN-6 checkpoint 1's texture scene against Godot 4.8's image (step 7, part 1) | — | 100% of the pixels within 8/255: largest difference 0/255 on lavapipe, 4/255 on NVIDIA; the Renderer's debug tests 331 s for 296 tests | the reference (lavapipe) | NVIDIA RTX 3050 Laptop and lavapipe, 30 December 2026 |
| REN-6 checkpoint 1's material scene against Godot 4.8's image (step 7, part 2) | — | lavapipe: 100% of the pixels within 8/255, largest difference 3/255, every cell; NVIDIA: 99.504% of the reference, smallest cell 99.278% (deep parallax), and within 3/255 of Godot's own NVIDIA image; Godot's NVIDIA and lavapipe images differ by as much, 64.5% of the alpha hash's cell within 8/255; the Renderer's debug tests 390 s for 299 tests | the reference (lavapipe) | NVIDIA RTX 3050 Laptop and lavapipe, 30 December 2026 |
| The shader preprocessor's conditions against Godot 4.8 (REN-6 checkpoint 1, step 7, part 3): 101 conditions, each in a `#if` and a `#elif` | Phase A's evaluator: 152 of 202 decided as Godot decides them (it fixed `^` and `~`, refused a division by zero, a negative shift, `- -1` and `!!1`, and took what Godot's Variant types refuse) | 202 of 202: the same code as Godot's, or a refusal where Godot refused; the Renderer's debug tests 389 s for 304 tests | the reference (Godot's binary) | NVIDIA RTX 3050 Laptop, 30 December 2026 |
| Culling, 10,000 and 50,000 instances | | | | |
| The culling's math against Godot 4.8's binary (REN-6 checkpoint 2, step 1) | — | 133 cases, all 3,930 numbers bit for bit | the reference | CPU (x86-64-v3, the Renderer without FMA contraction), 30 December 2026 |
| The occlusion culling (REN-6 checkpoint 2, step 2) | none (no occlusion buffer) | every pixel's depth within 1e-4 of its distance to the wall, perspective and orthogonal, on the calling thread and on a pool of four through Godot's three ways of splitting the work; Embree starts no thread (13 more with Godot's `rtcCommitScene`, 16 processors); the debug texture read back equal to the depths' log scale; the Renderer's debug tests 402 s for 333 tests | — (Godot has no test of it) | CPU and NVIDIA RTX 3050 Laptop, 30 December 2026 |
| The scene cull's state (REN-6 checkpoint 2, step 3) | Phase A's cull: no tree, a frustum test of every instance | 400 random queries against 300 leaves spread over 9×9×9 cells visit exactly the cells in reach and those with a far-reaching leaf, each once, by lookup and by walk; pairing, the box, ray and convex queries and the visibility entries across cells; the Renderer's debug tests 419 s for 349 tests | — (Godot has no test of it) | CPU and NVIDIA RTX 3050 Laptop, 30 December 2026 |

## Hours

| Slice | Hours |
| --- | --- |
