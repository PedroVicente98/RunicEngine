# Engine/Presentation/Renderer — Runic::Renderer

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): Godot's renderer in Runic types —
Device, Shaders, Storage, Scene, Effects, Canvas, Terrain; debug layers and view modes; the presenter's storage path.
Group: Presentation · Headless: no · First package: REN-1 (slice 2).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Runic::Core, Runic::Math, Runic::Window,
Runic::Assets; Vulkan-Headers, volk, the Vulkan Memory Allocator, glslang and SPIRV-Reflect (private).

## Reading order

The module follows RunicDocs › Godot-derived code › The boundary of every derived module. Start at the boundary:

1. `Public/RenderDevice.hpp` and `Public/RenderDeviceTypes.hpp` — the API the rest of the Engine calls.
2. `Source/Boundary/` — everything that enters or leaves: the window's Vulkan extensions and surfaces.
3. `Source/Device/RenderDevice.cpp` — Godot's RenderingDevice: resources, draw and compute lists, screens, frames.
4. `Source/Device/RenderGraph.cpp` — Godot's render graph: dependencies, levels, barriers, labels.
5. `Source/Device/DeviceDriver.hpp` and `Source/Drivers/Vulkan/` — the driver interface and its Vulkan driver.
6. `Public/BakedShader.hpp`, then `Source/Shaders/` — shaders (REN-2): a material's code goes through the
   preprocessor, the parser and the compiler (`ShaderCompiler`) into `ShaderRd`'s variants (glslang); `Bake/` and
   `CMakeLists.txt` the build-time path.
7. `Public/SceneRenderer.hpp` and `Public/SceneTypes.hpp`, then `Source/Scene/SceneRenderer.cpp` — the scene renderer
   (REN-3): the handles and what a frame does with them; its debug layers and view modes (REN-4); then the rendering
   server's parts it drives (REN-6): `Source/Scene/RendererCompositorRd.cpp` (the frame, the blits to the screens, the
   boot image) and `RendererViewport.cpp` (the viewports and `draw_viewports`), and the scene resources it holds:
   `Source/Scene/Shader.cpp` (Godot's Shader resource) and `Material.cpp` (Godot's materials; BaseMaterial3D writes a
   spatial shader from its properties).
8. `Source/Storage/` — textures, materials and meshes on the device (`MaterialStorage.cpp` keeps the shaders, materials,
   samplers and the global and instance shader uniforms, as Godot's does), and the environments, camera attributes and
   compositor effects the scene renderer holds; then `Source/Scene/`: `RendererSceneRender.hpp` (the interface a scene
   renderer implements, the camera data) and `RenderGeometryInstance.hpp` (an instance as the cull drives it),
   `SceneCull.cpp` (what is visible, the sun's shadow camera), `SceneShaderForwardClustered.cpp` (the scene shader, its
   variants and pipelines, on `Source/Shaders/PipelineHashMapRd.hpp`), `RendererSceneRenderRd.cpp` (the RD scene
   renderers' base: `render_scene`, the render buffers, the post-process and tonemap through `Source/Effects/`) and
   `RenderForwardClustered.cpp` (the geometry instances and their surface caches, the pipelines compiled ahead, the
   render lists on `Source/Storage/SortArray.hpp`, the shadow passes, then `_render_scene` in the order it records its
   passes); `Source/Shaders/Scene/` is the GLSL they compile.
9. `Source/Scene/DebugLayerRenderer.cpp` (Core's debug geometry as alpha elements) — REN-4.
10. `Source/Scene/CellOffsets.cpp` (one camera-relative offset per cell), `ShapeMeshes.cpp` (the presenter's meshes)
    and the presenter in `SceneRenderer.cpp` (`PresentShapes`) — REN-5.

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `RenderDevice.hpp` (the render device), `RenderDeviceTypes.hpp` (formats, usages, handles, descriptions, shader layouts), `BakedShader.hpp` (shaders compiled at build time), `SceneRenderer.hpp` and `SceneTypes.hpp` (the storage and the scene renderer), `RenderingServerEnums.hpp` (Godot's RenderingServer enums), `ShaderValue.hpp` (a shader uniform's typed value, Godot's Variant where the storage reads it) and `Color.hpp` (Godot's Color). No Vulkan types. | REN-1, REN-2, REN-3, REN-6 |
| [`Source/Boundary/`](Source/Boundary/README.md) | The only files that include other modules (Runic::Window): instance extensions and surfaces. | REN-1 |
| [`Source/Device/`](Source/Device/README.md) | The render device, the render graph, the driver interface. | REN-1, REN-3 |
| [`Source/Drivers/Vulkan/`](Source/Drivers/Vulkan/README.md) | Vulkan: the instance, GPU choice, validation and debug labels (context), and the driver. | REN-1 |
| [`Source/Shaders/`](Source/Shaders/README.md) | Godot's shading language (preprocessor, parser, GLSL compiler), GLSL templates, ShaderRD, glslang, reflection; Godot's Variant as a typed shader value and its property info. | REN-2, REN-6 |
| [`Source/Shaders/BuiltIn/`](Source/Shaders/BuiltIn/README.md) | The built-in GLSL, baked at build time. | REN-2, REN-3 |
| [`Source/Shaders/Scene/`](Source/Shaders/Scene/README.md) | Godot's scene shader and its includes, embedded as text and compiled with each material at run time. | REN-3 |
| [`Source/Storage/`](Source/Storage/README.md) | Textures and render targets, shaders and materials with the samplers and the global and instance shader uniforms, meshes: Godot's storage on the device; the dependency tracker and the uniform set, framebuffer and pipeline caches; the render buffers and scene data; Godot's LTC tables (`Ltc/`). | REN-3, REN-6 |
| [`Source/ImageCodecs/`](Source/ImageCodecs/README.md) | Godot's image decompressors (its bcdec, etcpak and astcenc modules), the decompress entries of Core's `ImageCodecs` the texture storage passes to `Image::Decompress`. | REN-6 |
| [`Source/Scene/`](Source/Scene/README.md) | The scene renderer: its handles, culling, the scene shader, Godot's RD scene renderer and the Forward+ frame; the debug layer, the view modes and the blit to a screen. | REN-3, REN-4, REN-6 |
| [`Source/Effects/`](Source/Effects/README.md) | Godot's effects: the tonemapper. | REN-6 |
| [`Bake/`](Bake/README.md) | `runic-shader-bake`, the build-time tool behind `runic_renderer_bake_shader`; `EmbedSources.cmake`, behind `runic_renderer_embed_sources`; `MakeLtcLut.cmake`, which writes the LTC tables' header. | REN-2, REN-3, REN-6 |
| `Tests/` | `RunicRendererTests`: the graph on a recording driver; the device on a GPU (a triangle, dependent dispatches, frames, a screen that is resized); the shader code (GLSL, templates, the preprocessor with Godot's own tests, the parser and compiler, the editor's code completion, materials drawn on a GPU, baked shaders and their layouts, the pipeline cache); the storage's dependency tracker and its framebuffer and pipeline caches, Godot's image decompressors, the texture storage and render targets, the material storage (the global and instance shader uniforms, samplers, shaders and materials, a drawable texture's blit) (REN-6); the device's REN-3 additions (views, samplers, arrays, indexed and multi-buffer draws, depth, specialization constants) and the scene renderer against Godot's image; the debug layer, the view modes, the render info, the scissor, wireframe pipelines and a target shown on a screen (REN-4); the forward renderer's lookup textures and base set, soft shadow filters, render buffer data, UV2 bake, panorama bake, scene UBO and the tonemapper's exposure (REN-6, step 6, part 4); the compositor and the viewports (part 5), with their occlusion buffers (checkpoint 2, step 2); Godot's material resources against the official Godot 4.8 binary's shaders, parameters and property lists (part 6); the checkpoint's reference scenes against Godot's images, the texture and material scenes (step 7, `ReferenceSceneTests.cpp`, their common parts in `ReferenceScene.hpp`), with the facade's StandardMaterial3D and include loader; the scene culling's foundations (`DynamicBvhTests.cpp`, `BinSortedArrayTests.cpp`, `SceneMathTests.cpp`), the occlusion culling (`OcclusionCullTests.cpp`, its private state in `OcclusionCullTestAccess.hpp`) and the scene cull's state with its cells (`SceneCullTests.cpp`) (REN-6 checkpoint 2). `Tests/Shaders/` holds the GLSL the tests bake and the material tests' template. | REN-1 to REN-4 |
| [`Tests/References/`](Tests/References/README.md) | Reference scenes: Godot projects the official Godot 4.8 binary renders (`render_reference.sh`), with the image, its raw pixels and the scene's numbers; the material resources' reference (`standard_materials/`: the shaders, parameters and property lists Godot's materials give); the texture scene (`textures/`: every image format and texture type, with the images' bytes); the material scene (`materials/`: StandardMaterial3D's and ORMMaterial3D's features, a cell each). | REN-3, REN-6 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | REN-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call; Vulkan, glslang and SPIRV-Reflect private; the bake tool and `runic_renderer_bake_shader`; the built-in and test bakes; the scene shader's embedded sources; the LTC tables' header; the tests see `Source/`, the window, SDL and the LTC tables. | REN-1, REN-2, REN-3, REN-6 |

## Origin

Every derived file carries Godot's MIT header and a line naming its origin. Godot 4.8-stable (6b1d992):

| Runic file | Godot file |
| --- | --- |
| `Public/RenderDeviceTypes.hpp`, `Source/Device/DeviceCommons.cpp` | `servers/rendering/rendering_device_commons.h`, `.cpp` |
| `Public/RenderDevice.hpp` | `servers/rendering/rendering_device.h`, `rendering_device_enums.h` (DeviceKind) |
| `Public/RenderingServerEnums.hpp` | `servers/rendering/rendering_server_enums.h` |
| `Source/Device/DeviceDriver.hpp`, `.cpp` | `servers/rendering/rendering_device_driver.h`, `.cpp` |
| `Source/Device/RenderGraph.hpp`, `RenderGraph.cpp` | `servers/rendering/rendering_device_graph.h`, `.cpp` |
| `Source/Device/RenderingDevice.hpp`, `.cpp`, `Source/Device/RenderDevice.cpp` | `servers/rendering/rendering_device.h`, `.cpp` (`RenderDevice.cpp` also `platform/linuxbsd/x11/display_server_x11.cpp`'s device creation) |
| `Source/Device/MultiUmaBuffer.hpp` | `servers/rendering/multi_uma_buffer.h` |
| `Source/Device/RenderingShaderLibrary.hpp` | `servers/rendering/rendering_shader_library.h` |
| `Source/Device/ErrorChecks.hpp` | `core/error/error_macros.h`, `core/error/error_list.cpp` (Godot's checks and error texts, D56) |
| `Source/Device/ProfileZones.hpp` | `core/profiling/profiling.h` (Godot's grouped zones, D60) |
| `Source/Device/ContextDriver.hpp`, `.cpp` | `servers/rendering/rendering_context_driver.h`, `.cpp` |
| `Source/Device/ShaderContainer.hpp`, `.cpp` | `servers/rendering/rendering_shader_container.h`, `.cpp` |
| `Source/Shaders/ShaderIncludeDb.hpp`, `.cpp` | `servers/rendering/shader_include_db.h`, `.cpp` |
| `Source/Storage/UniformSetCacheRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/uniform_set_cache_rd.h`, `.cpp` |
| `Source/Storage/FramebufferCacheRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/framebuffer_cache_rd.h`, `.cpp` |
| `Source/Storage/PipelineCacheRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/pipeline_cache_rd.h`, `.cpp` |
| `Source/Storage/ForwardIdStorage.hpp` | `servers/rendering/renderer_rd/storage_rd/forward_id_storage.h` |
| `Source/Storage/RendererUtilities.hpp`, `.cpp` | `servers/rendering/storage/utilities.h`, `.cpp` |
| `Source/Storage/RendererTextureStorage.hpp` | `servers/rendering/storage/texture_storage.h`, `servers/rendering/rendering_server_types.h` (`TextureInfo`) |
| `Source/ImageCodecs/ImageDecompressors.hpp` | `modules/bcdec/image_decompress_bcdec.h`, `modules/etcpak/image_decompress_etcpak.h`, `modules/astcenc/image_compress_astcenc.h` |
| `Source/ImageCodecs/ImageDecompressBcdec.cpp` | `modules/bcdec/image_decompress_bcdec.cpp`, `.h` |
| `Source/ImageCodecs/ImageDecompressEtcpak.cpp` | `modules/etcpak/image_decompress_etcpak.cpp`, `.h` |
| `Source/ImageCodecs/ImageDecompressAstcenc.cpp` | `modules/astcenc/image_compress_astcenc.cpp` (`_decompress_astc`), `.h` |
| `Source/Drivers/Vulkan/VulkanContext.hpp`, `.cpp` | `drivers/vulkan/rendering_context_driver_vulkan.h`, `.cpp` |
| `Source/Drivers/Vulkan/VulkanDriver.hpp`, `.cpp` | `drivers/vulkan/rendering_device_driver_vulkan.h`, `.cpp` |
| `Source/Shaders/ShaderLanguage.hpp`, `.cpp` | `servers/rendering/shader_language.h`, `.cpp` |
| `Source/Shaders/ShaderCompiler.hpp`, `.cpp` | `servers/rendering/shader_compiler.h`, `.cpp` |
| `Source/Shaders/ShaderPreprocessor.hpp`, `.cpp` | `servers/rendering/shader_preprocessor.h`, `.cpp` |
| `Source/Shaders/EditorLanguage.hpp` | `core/object/editor_language.h` (the completion types: `CompletionKind`, `CompletionLocation`, `TextEdit`, `CompletionOption`) |
| `Source/Shaders/Expression.hpp`, `.cpp` | `core/math/expression.h`, `.cpp` (what `ShaderExpression`'s tokens reach, since REN-6 checkpoint 1, step 7, part 3), `core/variant/variant.cpp` (`booleanize`), `core/variant/variant_op.h`, `.cpp` (the operators' rows for nil, booleans and integers) |
| `Source/Shaders/ShaderExpression.hpp`, `.cpp` | `servers/rendering/shader_expression.h`, `.cpp` |
| `Source/Shaders/ShaderTypes.hpp`, `.cpp` | `servers/rendering/shader_types.h`, `.cpp` |
| `Source/Shaders/ShaderWarnings.hpp`, `.cpp` | `servers/rendering/shader_warnings.h`, `.cpp` |
| `Source/Shaders/ShaderStrings.hpp`, `.cpp` | `core/string/ustring.h`, `.cpp` (the helpers the shader code calls; `to_int`, `hex_to_int` and `bin_to_int` whole since REN-6 checkpoint 1, step 7, part 3) |
| `Source/Shaders/ShaderTemplate.hpp`, `.cpp` | `servers/rendering/renderer_rd/shader_rd.h`, `.cpp` (the stage templates: `_add_stage`, `_build_variant_code`, `_build_variant_stage_sources`) and `glsl_builders.py` (`include_file_in_rd_header`, `build_rd_header`) |
| `Source/Shaders/ShaderRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/shader_rd.h`, `.cpp`, `servers/rendering/rendering_server_types.h` (`ShaderNativeSourceCode`) |
| `Source/Shaders/PipelineHashMapRd.hpp` | `servers/rendering/renderer_rd/pipeline_hash_map_rd.h` (since REN-6 checkpoint 1, step 6, part 1) |
| `Source/Shaders/GlslCompiler.hpp`, `.cpp` | `modules/glslang/register_types.cpp` |
| `Public/ShaderValue.hpp`, `Source/Shaders/ShaderValue.cpp` | `core/variant/variant.h`, `.cpp`, `variant_op.cpp`, `core/math/transform_2d.h`, `transform_3d.h`, `projection.cpp` (the conversions the storage and the shading language read) |
| `Source/Shaders/PropertyInfo.hpp` | `core/object/property_info.h` |
| `Public/Color.hpp` | `core/math/color.h`, `.cpp` |
| `Source/Shaders/BuiltIn/blit.glsl` | `servers/rendering/renderer_rd/shaders/blit.glsl` (unchanged) |
| `Source/Shaders/BuiltIn/tonemap.glsl` | `servers/rendering/renderer_rd/shaders/effects/tonemap.glsl` (unchanged) |
| `Source/Shaders/BuiltIn/integrate_dfg.glsl` | `servers/rendering/renderer_rd/shaders/forward_clustered/integrate_dfg.glsl` (unchanged) |
| `Source/Shaders/BuiltIn/best_fit_normal.glsl` | `servers/rendering/renderer_rd/shaders/forward_clustered/best_fit_normal.glsl` (unchanged; since REN-6 checkpoint 1, step 6, part 4) |
| `Source/Storage/Ltc/ltc_lut1.dds`, `ltc_lut2.dds` | `servers/rendering/storage/ltc/ltc_lut1.dds`, `ltc_lut2.dds` (unchanged data; their README is the line of origin) |
| `Source/Effects/ToneMapper.hpp`, `.cpp` | `servers/rendering/renderer_rd/effects/tone_mapper.h`, `.cpp` (since REN-6 checkpoint 1, step 6, part 4, D132) |
| `Source/Shaders/Scene/` | `servers/rendering/renderer_rd/shaders/` (the files the scene shader includes, and the texture blit's shader, unchanged; see its README) |
| `Source/Storage/TextureStorage.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/texture_storage.h`, `.cpp` (the textures since REN-6 checkpoint 1, step 5, part 3; the render targets since part 4; the texture blit shader, the drawable textures' blit and the canvas texture info since part 5) |
| `Source/Storage/RenderSceneBuffersRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h`, `.cpp` (the MSAA helpers since REN-6 checkpoint 1, step 5, part 4; whole since part 7) |
| `Source/Storage/RenderSceneBuffers.hpp` | `servers/rendering/storage/render_scene_buffers.h` (with `RenderSceneBuffersConfiguration`) |
| `Source/Storage/RenderBufferCustomDataRd.hpp` | `servers/rendering/renderer_rd/storage_rd/render_buffer_custom_data_rd.h` |
| `Source/Storage/RenderSceneData.hpp` | `servers/rendering/storage/render_scene_data.h` |
| `Source/Storage/RenderSceneDataRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/render_scene_data_rd.h`, `.cpp` (since REN-6 checkpoint 1, step 5, part 7; `update_ubo` since step 6, part 4) |
| `Source/Storage/MaterialStorage.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/material_storage.h`, `.cpp`, `servers/rendering/rendering_server.cpp` (`global_shader_uniform_type_get_shader_datatype`) (since REN-6 checkpoint 1, step 5, part 5) |
| `Source/Storage/RendererMaterialStorage.hpp` | `servers/rendering/storage/material_storage.h` |
| `Source/Storage/InstanceUniforms.hpp`, `.cpp` | `servers/rendering/instance_uniforms.h`, `.cpp` |
| `Source/Storage/VariantConverters.hpp` | `servers/rendering/storage/variant_converters.h` |
| `Source/Storage/SelfList.hpp` | `core/templates/self_list.h` |
| `Source/Storage/SortArray.hpp` | `core/templates/sort_array.h`, `core/typedefs.h` (`Comparator`) (since REN-6 checkpoint 1, step 6, part 3) |
| `Source/Storage/LightStorage.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/light_storage.h`, `.cpp` (the static format functions since REN-6 checkpoint 1, step 6, part 3, D128; the rest in checkpoint 3) |
| `Source/Storage/MeshStorage.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/mesh_storage.h`, `.cpp` (since REN-6 checkpoint 1, step 5, part 6; the skeletons and mesh instances in checkpoint 6) |
| `Source/Storage/RendererMeshStorage.hpp`, `.cpp` | `servers/rendering/storage/mesh_storage.h`, `.cpp` (the multimesh physics interpolation), `core/error/error_macros.cpp` (its warning) |
| `Source/Storage/SurfaceArrays.hpp`, `.cpp` | `servers/rendering/rendering_server.cpp` (the surface packing), `servers/rendering/rendering_server_types.h` (`SurfaceData`, `MeshInfo`) |
| `Source/Storage/Utilities.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/utilities.h`, `.cpp` |
| `Source/Storage/RendererEnvironmentStorage.hpp`, `.cpp` | `servers/rendering/storage/environment_storage.h`, `.cpp` (since REN-6 checkpoint 1, step 6, part 2, D126) |
| `Source/Storage/RendererCameraAttributes.hpp`, `.cpp` | `servers/rendering/storage/camera_attributes_storage.h`, `.cpp` (since REN-6 checkpoint 1, step 6, part 2, D126) |
| `Source/Storage/RendererCompositorStorage.hpp`, `.cpp` | `servers/rendering/storage/compositor_storage.h`, `.cpp` (since REN-6 checkpoint 1, step 6, part 2, D126) |
| `Source/Storage/RenderData.hpp` | `servers/rendering/storage/render_data.h` (`render_data.cpp` holds only the script bindings and is not taken) |
| `Source/Storage/RenderDataRd.hpp` | `servers/rendering/renderer_rd/storage_rd/render_data_rd.h` |
| `Source/Scene/TransformInterpolator.hpp`, `.cpp` | `core/math/transform_interpolator.h`, `.cpp` |
| `Source/Scene/SceneMath.hpp` | `core/math/projection.cpp`, `core/math/vector3.cpp` (the octahedral decoders too), `core/math/vector3.h` (normalization, `get_any_perpendicular`, the unary minus), `core/math/basis.cpp` (the axis and angle; `inverse`, `orthonormalized`, `looking_at`), `core/math/transform_3d.h` (`xform(AABB)`, the point and plane transforms), `core/math/transform_3d.cpp` (`inverse`, `affine_inverse`, `orthonormalized`, `looking_at`, `set_look_at`), `core/math/aabb.h` (`has_surface`, `get_longest_axis_size`, `grow_by`, `project_range_in_plane`, `quantize`), `core/math/plane.cpp` (`normalized`, `intersect_3`), `core/math/geometry_3d.cpp` (`compute_convex_mesh_points`), `core/math/math_funcs.h` (`lerp`, `fposmodp`, `deg_to_rad`, `rad_to_deg`), `core/math/color.h` (`srgb_to_linear`), `core/typedefs.h` (`MIN`, `MAX`, `CLAMP`), `core/math/vector2.h` (`min`, `max`), `core/math/projection.h` (`xform`), `servers/rendering/renderer_rd/storage_rd/material_storage.h`; what the culling calls since REN-6 checkpoint 2, step 1, and the occlusion culling since step 2 |
| `Source/Scene/DynamicBvh.hpp`, `.cpp` | `core/math/dynamic_bvh.h`, `.cpp` (since REN-6 checkpoint 2, step 1; Godot's is based on Bullet's Dbvh, whose zlib notice it keeps) |
| `Source/Scene/BinSortedArray.hpp` | `core/templates/bin_sorted_array.h` (since REN-6 checkpoint 2, step 1) |
| `Source/Scene/RendererSceneOcclusionCull.hpp`, `.cpp` | `servers/rendering/renderer_scene_occlusion_cull.h`, `.cpp` (since REN-6 checkpoint 2, step 2) |
| `Source/Scene/RaycastOcclusionCull.hpp`, `.cpp` | `modules/raycast/raycast_occlusion_cull.h`, `.cpp` (since REN-6 checkpoint 2, step 2; the scene renderer makes it as `modules/raycast/register_types.cpp` does) |
| `Source/Scene/RendererSceneCull.hpp`, `.cpp` | `servers/rendering/renderer_scene_cull.h`, `.cpp` (since REN-6 checkpoint 2, step 3: the scene's state; a pair of trees per cell, D160; the frame at step 5) |
| `Source/Scene/SceneCull.hpp`, `.cpp` | `servers/rendering/renderer_scene_cull.cpp`, `servers/rendering/renderer_rd/storage_rd/light_storage.cpp` (Phase A's frame, until REN-6 checkpoint 2, step 5) |
| `Source/Scene/SceneShaderForwardClustered.hpp`, `.cpp` | `servers/rendering/renderer_rd/forward_clustered/scene_shader_forward_clustered.h`, `.cpp` (whole since REN-6 checkpoint 1, step 6, part 1) |
| `Source/Scene/RendererSceneRender.hpp`, `.cpp` | `servers/rendering/renderer_scene_render.h`, `.cpp` (but `set_multiview_camera`, XR's, excluded: desktop only, and the 32 calls whose whole body is a later module's, D131), `servers/rendering/rendering_server_types.h` (`RenderInfo`) |
| `Source/Scene/RendererSceneRenderRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/renderer_scene_render_rd.h`, `.cpp` (since REN-6 checkpoint 1, step 6, part 4) |
| `Source/Scene/RenderGeometryInstance.hpp`, `.cpp` | `servers/rendering/renderer_geometry_instance.h`, `.cpp`, `core/math/basis.cpp` (`get_scale_abs`) |
| `Source/Scene/DebugLayerRenderer.hpp`, `.cpp` | `editor/scene/3d/node_3d_editor_gizmos.cpp` (`EditorNode3DGizmoPlugin::create_material`: the gizmo materials' settings, since REN-6 checkpoint 1, step 6, part 6; before it, the code BaseMaterial3D writes for them), `scene/resources/immediate_mesh.cpp` (`surface_end`'s packing of a stream); the streams from Core's DebugGeometry are Runic's |
| `Source/Scene/RendererCompositor.hpp`, `.cpp` | `servers/rendering/renderer_compositor.h`, `.cpp`, `servers/rendering/rendering_server_types.h` (`BlitToScreen`, `get_splash_stretched_screen_rect`) (since REN-6 checkpoint 1, step 6, part 5) |
| `Source/Scene/RendererCompositorRd.hpp`, `.cpp` | `servers/rendering/renderer_rd/renderer_compositor_rd.h`, `.cpp` (since REN-6 checkpoint 1, step 6, part 5; GL's create, make_current and is_viable excluded) |
| `Source/Scene/RendererViewport.hpp`, `.cpp` | `servers/rendering/renderer_viewport.h`, `.cpp` (since REN-6 checkpoint 1, step 6, part 5; the canvases with REN-7, XR excluded) |
| `Source/Scene/Material.hpp`, `.cpp` | `scene/resources/material.h`, `.cpp`, `core/math/math_funcs_binary.h` (`floor_log2`, `get_num_bits`), `core/templates/hashfuncs.h` (`hash_djb2_buffer`), `core/object/object.cpp` and `core/object/class_db.cpp` (`set`, `get`, the property list and its revert values), `core/variant/variant.cpp` (`can_convert`, `can_convert_strict`), `core/variant/binder_common.h` (`VariantCasterAndValidate`), `core/string/ustring.cpp` (`capitalize`) (since REN-6 checkpoint 1, step 6, part 6; `_mark_initialized` with REN-7, texture streaming with checkpoint 6, the editor's calls with slice 18) |
| `Source/Scene/Shader.hpp`, `.cpp` | `scene/resources/shader.h`, `.cpp`, `servers/rendering/rendering_server_default.h` (`shader_create_from_code`, `material_create_from_shader`), `servers/rendering/rendering_server_default.cpp` (`_free`) (since REN-6 checkpoint 1, step 6, part 6; VisualShader excluded) |
| `Source/Scene/RenderForwardClustered.hpp`, `.cpp` | `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.h`, `.cpp` (the geometry instances, pipelines, lists and shadow passes since REN-6 checkpoint 1, step 6, part 3; the frame since part 4), `servers/rendering/renderer_rd/storage_rd/light_storage.cpp` (the directional shadow atlas and light buffers it stands in for until checkpoint 3) |
| `Source/Scene/SceneRenderer.cpp` | `servers/rendering/renderer_scene_cull.cpp` (`render_camera`, `_render_scene` and `_render_get_environment`, for a camera per viewport and one scenario until checkpoint 2, D136), `servers/rendering/rendering_server_default.cpp` (`_init`'s order and `_draw`'s frame); the rest is Runic's own |
