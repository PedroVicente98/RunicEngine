# REN-6 checkpoint 1, step 3 — the device whole (work notes; survive compaction)

Godot files (4.8-stable): rendering_device.h (2,091) + .cpp (10,559), rendering_device_graph.h (968) + .cpp (2,885),
multi_uma_buffer.h (417), rendering_shader_library.h (54). rendering_shader_container was done in step 2.

Order: graph header -> graph cpp (DONE: tree/RenderGraph.hpp, tree/RenderGraph.cpp) -> Math Rect2i (DONE, in tree:
Engine/Foundation/Math/Public/Rect2i.hpp + test) -> Core Rid/RidOwner/TypedRid (DONE, in tree: Core/Public/Rid.hpp,
RidOwner.hpp, Tests/RidTests.cpp, docs) -> device: public types + facade (tree/RenderDevice.hpp), Godot's whole class
as Detail::RenderingDevice (tree/RenderingDevice.hpp, tree/RenderingDevice.cpp in parts d1..dN, Godot's order),
facade forwards (tree/RenderDevice.cpp) -> multi_uma_buffer, shader library -> callers (Renderer Storage/Scene/
Shaders/Tests, DevOverlay ImGuiRenderer, EditorUI ImGuiDeviceRenderer, RunicClient/RunicEditor programs) -> build ->
tests -> 3 presets -> docs -> commit. WIP goes to phase-b/wip-ren6-step3/ (D4) when a session must stop.

Decisions (to record in Active development as D50+):
- D50 step 3 = graph + device together, parts in WIP until it builds (as step 2).
- D51 (REVISED, RunicDocs decides: Godot-derived code › RID, RID_Owner = "typed handles with a generation, in chunked
  pools as fast as RID_Owner"): Core::Rid (Godot's RID whole) + Core::TypedRid<Tag> (typed, explicit from Rid, converts
  to Rid where Godot takes any id: free_rid, uniform ids, owner checks); Core::RidOwner/RidPtrOwner/RidAlloc = Godot's
  RID_Owner whole (chunks, free list, validators = generations). Home: Core (Godot's core/templates; Text and Audio
  ports will share it). Validator counter: one process-wide atomic as Godot's base_id (provisional; alt: a counter
  object handed to each pool — costs a constructor argument per pool). Device kinds: BufferId (all 5 buffer owners),
  TextureId, FramebufferId, SamplerId, VertexArrayId, IndexArrayId, ShaderId, UniformSetId, RenderPipelineId,
  ComputePipelineId, RaytracingPipelineId, AccelerationStructureId, HitSbtId (Phase A names kept).
- D53 Godot's Rect2i -> Math::Rect2i (Math owns math types); PixelRect and Region go.
- D54 graph secondary command buffer tasks + pipeline cache save task -> Core::WorkerPool jobs (pool optional).
- D55 public RenderDevice = Godot's public API (PascalCase names, Runic types) forwarding to Detail::RenderingDevice
  (Godot's whole class, private); Phase A's specs (BufferSpec, TextureSpec, RenderPipelineSpec...) go; script
  bindings (_bind_methods, RD* Ref wrappers, *_bind_compat_*) stay out (RunicDocs › Godot-derived code › Left
  behind). Alt: one class with pimpl state (every Godot body rewritten to m_Impl->), or Godot's class public (drags
  driver/Vulkan-side types into the public header).
- D52 screens keyed by Godot's WindowId; the device gains WindowCreate/WindowDestroy handing the window's surface to
  the context (Godot's DisplayServer does it; Runic has none holding the context).
- D56 Godot's error macros -> Renderer-private Source/Device/ErrorChecks.hpp (RUNIC_ERR_* with a kErrorArea per file,
  Godot's error codes as ErrInvalidParameter() etc.). Alt: each check expanded to if/log/return (step 2's style, ~750
  checks, triples the lines and drifts from Godot's shape), or a Core port of error_macros.h (Godot's core is left
  behind per RunicDocs).
- D57 ShaderIncludeDB ported (Source/Shaders/ShaderIncludeDb) with Godot's static registry (process-wide, provisional;
  alt: a registry the device owns). GlslCompiler gains Godot's CompileGlslangShader (language/SPIR-V versions from the
  driver's container format, debug info flag from the spec); CompileGlsl (REN-2's diagnostics form) keeps Vulkan
  1.1/SPIR-V 1.3 until step 4 (Godot's Vulkan container gives SPIR-V 1.4 to ray tracing stages: step 4 must pass it).
- D58 Godot's settings the device reads (project settings, command line, OS, Engine) -> RenderDeviceSpec fields with
  Godot's defaults; GODOT_RG_* environment variables -> RUNIC_RG_REORDER / RUNIC_RG_FULL_BARRIERS (read the way
  Phase A reads RUNIC_GPU). Godot's singleton (get_singleton) is not ported.

Progress (2026-12-28):
- Header tree/RenderDevice.hpp: public types + spec + ValidationReport DONE; facade class TO DO (end of step).
- tree/RenderingDevice.hpp compiles (synck.sh in the scratchpad: overlay include dir with the WIP headers first).
- tree/RenderingDevice.cpp: d1 (Godot 31-1115), d2 (1115-2106), d3 (2106-3215: texture init/update/shared fallback/
  clears/get data/copy/resolve), d4 (3215-4211: render passes, VRS, framebuffers, samplers, vertex/index buffers,
  FramebufferFormatKey::operator<, VertexDescriptionKey ==/Hash), d5a (4211-4955: shaders, uniform buffers, uniform
  sets), d5b (4955-5486: render/compute/ray tracing pipelines, SBT buffer), d6 (5486-6511: screens, draw lists) DONE;
  d7a (6511-7100: ray tracing and compute lists, deprecated split/barrier calls), d7b (7100-7563: transfer workers),
  d8a (7563-8585: make-mutable helpers, free, texture replacement, names, labels, device info, swap/submit/sync,
  pending frees, frame begin/end/execute/stall) DONE; all compile with no warnings. Next d9 (8585-9325: initialize,
  pipeline cache, ...), then the rest (timing, limits, finalize, local devices, memory reports, make_current).
- In place in the repo (uncommitted): Public/RenderDeviceTypes.hpp (Phase A types removed; SamplerState,
  VertexAttribute, kAttributeOwnBinding, kNoTextureSamples, kNoTextureSliceType, kTextureSliceTypeCount, Stepify),
  Source/Device/DeviceDriver.hpp (PixelRect -> Math::Rect2i, DriverVertexAttribute -> VertexAttribute, SamplerSpec ->
  SamplerState), Drivers/Vulkan/VulkanDriver.hpp/.cpp (same), Tests/RecordingDriver.hpp, Tests/DeviceCommonsTests.cpp,
  Source/Shaders/GlslCompiler.hpp/.cpp (CompileGlslangShader). New in tree/: ShaderIncludeDb.hpp/.cpp.
- Old Phase A device code (Source/Device/RenderDevice.cpp, DeviceResources.hpp, HandlePool.hpp, old RenderGraph)
  no longer compiles against these types: it is replaced at the end of the step.
- D59 (revised in d8) Godot's hash_murmur3_one_32/one_64 and hash_fmix32 now live in Core/Public/HashFunctions.hpp
  (core/templates/hashfuncs.h, the three functions the ports use), beside Core's PagedAllocator.hpp and SpinLock.hpp
  (core/templates/paged_allocator.h, core/os/spin_lock.h), which Godot's uniform set cache needs; Core is Godot's
  core/templates' home (as for Rid/RidOwner); tests: Core/Tests/PagedAllocatorTests.cpp (hash values = Godot's).
  The device cpp uses them (using-declarations); Rect2i keeps its private copy (Math cannot depend on Core).
- D60 (provisional) Godot's GodotProfileZone* macros -> Renderer-private Source/Device/ProfileZones.hpp on Core's
  ZoneScope (a std::optional per group, re-emplaced by each grouped zone); zone names are the Runic names of the
  same calls ("m_Driver->CommandPoolReset"). Alt: RUNIC_ZONE_GROUPED in Core's CpuTimeline.hpp (cost later: move
  ~10 lines, one include per user).
- D61 (provisional) Godot's Engine::get_frames_drawn (frames[frame].index) -> RenderingDevice::SetEngineFramesDrawn,
  fed by the caller (the facade forwards it). Alt: the device's own m_FramesDrawn (cost: one line, drop the setter).
- D62 (provisional) Godot's UniformSetCacheRD -> Source/Storage/UniformSetCacheRd.hpp/.cpp (port map destination was
  open): registers itself with its device (SetUniformSetCache; Godot's singleton) and each entry names its cache
  (owner field) so the invalidation callback needs no global; texture_replace_rid checks the cache exists (Godot's
  always does). get_cache_array (script binding) stays out (D55). Alt: Source/Device/ (cost: move two files).
- D63 (to do) Step 2 mapped Godot's VersatileResource::allocate/free on the driver's PagedAllocator to new/delete
  (VulkanDriver.cpp, 23 uses): a gap (RunicDocs: PagedAllocator -> pools with the same costs). Fix in this step:
  port VersatileResourceTemplate into DeviceDriver.hpp on Core::PagedAllocator<..., true> and use it as Godot does.
- D64 (provisional) Godot's is_main_instance = (singleton == this) && a main window -> a device made for a window
  (Runic has no singleton: two windowed devices at once would both count). It logs Godot's header, keeps the pipeline
  cache and may not Submit/Sync. spec.pipelineCachePath is the folder Godot calls user://vulkan/ (empty: no cache);
  the file is Godot's pipelines.<method>.<device>[.editor].cache (spec.renderingMethod, Godot's
  OS::get_current_rendering_method, default forward_plus; ValidateFilename = Godot's validate_filename; to_lower on
  ASCII letters only). Alt: any facade-made device is main (cost: one condition; the pipeline cache tests need an
  offscreen window either way). Phase A's PipelineCacheTests move to an offscreen window (SDL offscreen driver).
- d9 notes: Godot's get_ticks_usec -> microseconds of Core::MonotonicNow (Godot counts from its start; only compared);
  OS::get_processor_count -> std::thread::hardware_concurrency (1 when unknown); Engine::get_gpu_index -> RUNIC_GPU
  (D58); nearest_power_of_2_templated -> the cpp's NextPowerOf2 (same value for 32 bits); the pipeline cache save task
  runs on spec.workerPool (none: inline); CreateLocalDevice returns the Detail device (the facade wraps it).
- d8 notes: SpanOfOne(x) in DeviceDriver.hpp (Godot's VectorView(const T &)); kFlatRegionDepth (device cpp) and
  kSingleSet (graph cpp) name the 1s; FreeInternal reads the uniform set's invalidation callback before freeing its
  RID (Godot reads it after, from the pool's element: same values). Godot bugs kept: ray tracing trace_rays and
  compute dispatch read the bound uniform set without a null check (as Godot).
- ErrorChecks.hpp gained RUNIC_CRASH_BAD_UNSIGNED_INDEX (Godot's CRASH_BAD_UNSIGNED_INDEX, which LocalVector's
  operator[] runs); used where Godot's own code would index out of range (resolve attachments, below).
- Header defaults: viewCount = kSingleView (new public constant), vrsAttachment = kAttachmentUnused (Godot's -1).
  TO DO at the end: name every remaining bare default in RenderingDevice.hpp (BufferInitialize requiredAlign = 32,
  pass = 0, ...).
- Godot bugs kept (to list in Renderer ARCHITECTURE.md + parity rows): VertexDescriptionKey ignores binding (== and
  hash); FramebufferFormatKey::operator< ignores depth_resolve_attachment; _render_pass_create sets resolve
  attachments' load op by the unremapped index before the unused check (crashes on an unused one, as Godot's
  LocalVector does), pushes preserve attachments and the FDM reference unremapped; framebuffer_format_create_empty
  returns 0 (not INVALID_ID) when the render pass fails; hit_sbt_range_alloc returns ERR_UNAVAILABLE (2) as a range.
- Mapping notes: HashSet iteration order (Godot: insertion order) -> std::unordered_set order (dependencies added in
  another order; only free order differs). Index validation (DEBUG_ENABLED) always on (D27); index data read with
  memcpy (Godot casts the byte pointer).
- d5b/d6 notes: enum counts added in RenderDeviceTypes.hpp (kPrimitiveTopologyCount, kCullModeCount, kStencilOpCount,
  kLogicOpCount, kBlendFactorCount, kBlendOpCount, kColorSpaceCount + kNoColorSpace = Godot's COLOR_SPACE_MAX);
  RenderPipeline::Validation::dynamicState stays uint32 (Godot's type; the bits come from Raw(flags)); compute
  localGroupSize[kComputeAxes]. Godot's FixedVector<..., 32> in draw_list_bind_vertex_buffers_format ->
  Core::FixedVector + local ResizeInitialized/PushBack helpers with Godot's log-and-continue past the capacity.
  Godot bug kept: screen_get_pre_rotation_degrees returns ERR_CANT_CREATE (20) as degrees with no swap chain;
  draw_list_begin_for_screen returns 0 (not INVALID_ID) when the surface is missing. Flag helpers compare to E{}
  (DrawFlags has DefaultAll, not None).
