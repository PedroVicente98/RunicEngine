# REN-6 checkpoint 1's material scene (step 7): StandardMaterial3D and ORMMaterial3D, a feature or two a cell, on
# spheres and quads in front of a wall, under a sun with an orthogonal shadow, seen by a perspective camera. Renders it,
# saves the viewport as reference.png (its raw pixels as reference.rgba), and writes scene.txt (every number the Runic
# test builds the same scene from: the meshes' arrays, the materials' settings, the instances, each cell's place in the
# image, the light, the camera, the environment) and textures.bin (the textures' bytes as Godot holds them, mipmaps
# included). Tests/ReferenceSceneTests.cpp reads them.
#
# Left out, each for a reason of its own: what reads the screen or the depth texture (refraction, proximity fade) and
# subsurface scattering come with later checkpoints' scenes; alpha antialiasing needs MSAA, and anisotropic filtering is
# the device's own (each GPU filters its way), so neither can match Godot's image on another device; point size and
# particle trails need points and particles, which the scene renderer's meshes do not draw.
extends SceneTree

const kFramesBeforeCapture := 8
const kColumns := 10
const kRows := 7
const kViewportWidth := 1280
const kViewportHeight := 720
const kFov := 30.0
const kDistance := 13.8
const kWallDepth := -0.6
const kWallSize := Vector2(14.0, 8.4)
const kBehindWall := -1.2
const kSphereRadius := 0.4
const kQuadSide := 0.8
const kTextureSize := 64
const kDetailSize := 32
const kBackground := Color(0.25, 0.27, 0.3)
const kAmbient := Color(0.3, 0.3, 0.3)
const kFormatRgba8 := "RGBA8"

# The alpha hash's cell is the last: Godot's hash (hash_3d) multiplies the sine of large numbers by 10^4, so its pattern
# is each GPU's own sine, and its shadow falls off the grid, into no other cell.
#
# A cell's material: its name, class, mesh, settings (render.gd's property=type:value, as standard_materials' list
# writes them, a texture by its name), and where its instances go (z, rotation in degrees, scale; extra instances).
const kCells: Array = [
	["default", "Standard", "sphere", "", {}],
	["albedo_color", "Standard", "sphere", "albedo_color=c:0.8,0.3,0.2,1 roughness=f:0.4", {}],
	["metallic", "Standard", "sphere", "albedo_color=c:0.9,0.75,0.4,1 metallic=f:1 roughness=f:0.25", {}],
	["metallic_specular", "Standard", "sphere", "metallic=f:0.5 metallic_specular=f:1 roughness=f:0.1 albedo_color=c:0.3,0.5,0.8,1", {}],
	["lambert", "Standard", "sphere", "diffuse_mode=i:1 albedo_color=c:0.7,0.7,0.3,1", {}],
	["lambert_wrap", "Standard", "sphere", "diffuse_mode=i:2 roughness=f:0.5 albedo_color=c:0.3,0.7,0.4,1", {}],
	["toon", "Standard", "sphere", "diffuse_mode=i:3 specular_mode=i:1 roughness=f:0.3 albedo_color=c:0.9,0.5,0.6,1", {}],
	["specular_disabled", "Standard", "sphere", "specular_mode=i:2 roughness=f:0.2 albedo_color=c:0.5,0.5,0.9,1", {}],
	["unshaded", "Standard", "sphere", "shading_mode=i:0 albedo_color=c:0.2,0.6,0.9,1", {}],
	["per_vertex", "Standard", "sphere", "shading_mode=i:2 roughness=f:0.3 albedo_color=c:0.8,0.6,0.3,1", {}],

	["albedo_texture", "Standard", "sphere", "albedo_texture=t:checker", {}],
	["uv1_scale_offset", "Standard", "sphere", "albedo_texture=t:checker uv1_scale=v3:2,1,1 uv1_offset=v3:0.25,0.5,0 albedo_texture_force_srgb=b:true", {}],
	["vertex_color", "Standard", "sphere", "vertex_color_use_as_albedo=b:true", {}],
	["vertex_color_srgb", "Standard", "sphere", "vertex_color_use_as_albedo=b:true vertex_color_is_srgb=b:true", {}],
	["roughness_metallic", "Standard", "sphere", "roughness_texture=t:orm roughness_texture_channel=i:1 metallic_texture=t:orm metallic_texture_channel=i:2 metallic=f:1 albedo_color=c:0.8,0.8,0.8,1", {}],
	["orm", "ORM", "sphere", "orm_texture=t:orm ao_enabled=b:true albedo_color=c:0.7,0.6,0.5,1", {}],
	["normal_map", "Standard", "sphere", "normal_enabled=b:true normal_texture=t:normal albedo_color=c:0.7,0.7,0.7,1", {}],
	["normal_negative", "Standard", "sphere", "normal_enabled=b:true normal_texture=t:normal normal_scale=f:-2 albedo_texture=t:checker", {}],
	["bent_normal", "Standard", "sphere", "bent_normal_enabled=b:true bent_normal_texture=t:normal albedo_color=c:0.6,0.8,0.6,1", {}],
	["heightmap", "Standard", "sphere", "heightmap_enabled=b:true heightmap_texture=t:height heightmap_scale=f:8 heightmap_flip_texture=b:true albedo_texture=t:checker", {}],

	["deep_parallax", "Standard", "sphere", "heightmap_enabled=b:true heightmap_texture=t:height heightmap_deep_parallax=b:true heightmap_min_layers=i:8 heightmap_max_layers=i:32 heightmap_scale=f:8 heightmap_flip_tangent=b:true heightmap_flip_binormal=b:true albedo_texture=t:checker", {}],
	["emission", "Standard", "sphere", "emission_enabled=b:true emission=c:1,0.4,0.1,1 emission_energy_multiplier=f:2 albedo_color=c:0.2,0.2,0.2,1", {}],
	["emission_texture_uv2", "Standard", "sphere", "emission_enabled=b:true emission=c:0.2,0.8,1,1 emission_texture=t:emission emission_on_uv2=b:true emission_operator=i:1", {}],
	["rim", "Standard", "sphere", "rim_enabled=b:true rim=f:1 rim_tint=f:0.5 rim_texture=t:orm albedo_color=c:0.3,0.5,0.2,1", {}],
	["clearcoat", "Standard", "sphere", "clearcoat_enabled=b:true clearcoat=f:1 clearcoat_roughness=f:0.1 clearcoat_texture=t:orm roughness=f:0.8 albedo_color=c:0.6,0.1,0.1,1", {}],
	["anisotropy", "Standard", "sphere", "anisotropy_enabled=b:true anisotropy=f:0.8 metallic=f:1 roughness=f:0.3 albedo_color=c:0.8,0.8,0.85,1", {}],
	["anisotropy_flowmap", "Standard", "sphere", "anisotropy_enabled=b:true anisotropy=f:-0.7 anisotropy_flowmap=t:flowmap metallic=f:1 roughness=f:0.3 albedo_color=c:0.85,0.7,0.5,1", {}],
	["ao", "Standard", "sphere", "ao_enabled=b:true ao_texture=t:orm ao_light_affect=f:0.8 ao_texture_channel=i:0", {}],
	["ao_uv2", "Standard", "sphere", "ao_enabled=b:true ao_texture=t:height ao_on_uv2=b:true ao_light_affect=f:0.5 ao_texture_channel=i:4", {}],
	["backlight", "Standard", "sphere", "backlight_enabled=b:true backlight=c:0.9,0.3,0.1,1 backlight_texture=t:checker", {}],

	["detail_mix", "Standard", "sphere", "detail_enabled=b:true detail_mask=t:mask detail_albedo=t:detail_albedo detail_blend_mode=i:0 albedo_texture=t:checker", {}],
	["detail_add_uv2", "Standard", "sphere", "detail_enabled=b:true detail_albedo=t:detail_albedo detail_blend_mode=i:1 detail_uv_layer=i:1 uv2_scale=v3:3,3,1 uv2_offset=v3:0.1,0.2,0 albedo_color=c:0.4,0.4,0.4,1", {}],
	["detail_sub_normal", "Standard", "sphere", "detail_enabled=b:true detail_albedo=t:detail_albedo detail_normal=t:normal detail_blend_mode=i:2 normal_enabled=b:true albedo_color=c:0.9,0.9,0.9,1", {}],
	["detail_mul", "Standard", "sphere", "detail_enabled=b:true detail_albedo=t:detail_albedo detail_mask=t:mask detail_blend_mode=i:3 albedo_color=c:0.9,0.9,0.5,1", {}],
	["triplanar", "Standard", "sphere", "uv1_triplanar=b:true uv1_triplanar_sharpness=f:4 albedo_texture=t:checker uv1_scale=v3:2,2,2", {}],
	["world_triplanar", "Standard", "sphere", "uv1_triplanar=b:true uv1_world_triplanar=b:true albedo_texture=t:checker", {}],
	["uv2_triplanar_ao", "Standard", "sphere", "uv2_triplanar=b:true uv2_world_triplanar=b:true uv2_triplanar_sharpness=f:2 ao_enabled=b:true ao_on_uv2=b:true ao_texture=t:orm uv2_scale=v3:3,3,3 ao_light_affect=f:1", {}],
	["msdf", "Standard", "quad", "albedo_texture=t:msdf albedo_texture_msdf=b:true msdf_pixel_range=f:8 msdf_outline_size=f:2 transparency=i:1 shading_mode=i:0 albedo_color=c:1,0.9,0.2,1", {}],
	["filter_nearest", "Standard", "quad", "albedo_texture=t:checker texture_filter=i:0 uv1_scale=v3:3,3,1", {}],
	["filter_nearest_mipmap", "Standard", "quad", "albedo_texture=t:checker texture_filter=i:2 uv1_scale=v3:4,4,1", {}],

	["alpha_blend", "Standard", "sphere", "transparency=i:1 albedo_texture=t:albedo_alpha", {}],
	["alpha_scissor", "Standard", "sphere", "transparency=i:2 alpha_scissor_threshold=f:0.5 albedo_texture=t:albedo_alpha", {}],
	["filter_linear_repeat_off", "Standard", "quad", "albedo_texture=t:checker texture_filter=i:1 texture_repeat=b:false uv1_scale=v3:2,2,1 uv1_offset=v3:-0.5,-0.5,0", {}],
	["depth_prepass", "Standard", "sphere", "transparency=i:4 albedo_texture=t:albedo_alpha", {}],
	["blend_add", "Standard", "sphere", "blend_mode=i:1 albedo_color=c:0.4,0.2,0.1,1", {}],
	["blend_sub", "Standard", "sphere", "blend_mode=i:2 albedo_color=c:0.2,0.2,0.4,1", {}],
	["blend_mul", "Standard", "sphere", "blend_mode=i:3 albedo_color=c:0.9,0.6,0.3,1", {}],
	["blend_premult", "Standard", "sphere", "blend_mode=i:4 transparency=i:1 albedo_color=c:0.6,0.3,0.8,0.5", {}],
	["cull_front", "Standard", "sphere", "cull_mode=i:1 albedo_color=c:0.5,0.8,0.5,1", {}],
	["cull_disabled", "Standard", "quad", "cull_mode=i:2 albedo_texture=t:checker", {"rotation": Vector3(0, 180, 0)}],

	["no_depth_test", "Standard", "sphere", "no_depth_test=b:true albedo_color=c:0.9,0.9,0.2,1", {"z": kBehindWall}],
	["depth_draw_always", "Standard", "sphere", "transparency=i:1 depth_draw_mode=i:1 albedo_color=c:0.2,0.7,0.7,0.5", {}],
	["depth_draw_never", "Standard", "sphere", "depth_draw_mode=i:2 albedo_color=c:0.7,0.2,0.7,1", {}],
	["grow", "Standard", "sphere", "grow=b:true grow_amount=f:0.08 albedo_color=c:0.6,0.6,0.2,1", {}],
	["fixed_size", "Standard", "quad", "fixed_size=b:true shading_mode=i:0 albedo_texture=t:checker", {"scale": Vector3(0.05, 0.05, 0.05)}],
	["billboard", "Standard", "quad", "billboard_mode=i:1 albedo_texture=t:checker", {"rotation": Vector3(0, 70, 0)}],
	["billboard_fixed_y", "Standard", "quad", "billboard_mode=i:2 billboard_keep_scale=b:true albedo_texture=t:checker", {"rotation": Vector3(30, 70, 0), "scale": Vector3(1.2, 0.8, 1)}],
	["billboard_particles", "Standard", "quad", "billboard_mode=i:3 particles_anim_h_frames=i:2 particles_anim_v_frames=i:2 particles_anim_loop=b:true albedo_texture=t:checker", {}],
	["z_clip_scale", "Standard", "sphere", "use_z_clip_scale=b:true z_clip_scale=f:0.05 albedo_color=c:0.3,0.9,0.3,1", {"z": kBehindWall}],
	["fov_override", "Standard", "sphere", "use_fov_override=b:true fov_override=f:40 albedo_color=c:0.9,0.3,0.6,1", {}],

	["distance_fade_pixel_alpha", "Standard", "sphere", "distance_fade_mode=i:1 distance_fade_min_distance=f:14 distance_fade_max_distance=f:15.5 albedo_color=c:0.9,0.5,0.2,1", {}],
	["distance_fade_pixel_dither", "Standard", "sphere", "distance_fade_mode=i:2 distance_fade_min_distance=f:14 distance_fade_max_distance=f:15.5 albedo_color=c:0.2,0.5,0.9,1", {}],
	["distance_fade_object_dither", "Standard", "sphere", "distance_fade_mode=i:3 distance_fade_min_distance=f:14 distance_fade_max_distance=f:15.5 albedo_color=c:0.5,0.9,0.2,1", {}],
	["stencil_outline", "Standard", "sphere", "stencil_mode=i:1 stencil_color=c:1,0.5,0,1 stencil_outline_thickness=f:0.04 albedo_color=c:0.5,0.5,0.6,1", {}],
	["stencil_xray", "Standard", "sphere", "stencil_mode=i:2 stencil_color=c:0,1,0.5,1 albedo_color=c:0.6,0.5,0.5,1", {"extra": [["occluder", "quad", Vector3(-0.15, 0, 0.6), Vector3(0.6, 0.6, 0.6)]]}],
	["render_priority", "Standard", "quad", "transparency=i:1 render_priority=i:1 albedo_color=c:0.9,0.2,0.2,0.6", {"at": Vector3(-0.12, 0.1, -0.1), "scale": Vector3(0.75, 0.75, 0.75), "extra": [["priority_front", "quad", Vector3(0.12, -0.1, 0.1), Vector3(0.75, 0.75, 0.75)]]}],
	["shadow_to_opacity", "Standard", "quad", "shadow_to_opacity=b:true albedo_color=c:0.9,0.2,0.2,1", {"z": -0.45, "scale": Vector3(1.2, 1.2, 1.2), "extra": [["caster", "sphere", Vector3(-0.2, 0.2, 0.15), Vector3(0.4, 0.4, 0.4)]]}],
	["disable_receive_shadows", "Standard", "quad", "disable_receive_shadows=b:true albedo_color=c:0.8,0.8,0.8,1", {"z": -0.45, "scale": Vector3(1.2, 1.2, 1.2), "extra": [["caster", "sphere", Vector3(-0.2, 0.2, 0.15), Vector3(0.4, 0.4, 0.4)]]}],
	["disable_ambient_light", "Standard", "sphere", "disable_ambient_light=b:true albedo_color=c:0.7,0.7,0.9,1", {}],
	["alpha_hash", "Standard", "sphere", "transparency=i:3 alpha_hash_scale=f:1 albedo_texture=t:albedo_alpha", {}],
]

# The materials only the wall and the cells' extra instances use.
const kOtherMaterials: Array = [
	["wall", "Standard", "albedo_color=c:0.75,0.75,0.75,1"],
	["occluder", "Standard", "albedo_color=c:0.5,0.5,0.5,1"],
	["caster", "Standard", ""],
	["priority_front", "Standard", "transparency=i:1 albedo_color=c:0.2,0.3,0.9,0.6"],
]

var frames := 0
var failed := false
var lines: PackedStringArray = []
var blob := PackedByteArray()
var root3d: Node3D
var camera: Camera3D
var meshes := {}
var textures := {}
var materials := {}

func floats(values: Array) -> String:
	var parts: PackedStringArray = []
	for v in values:
		parts.append(String.num_scientific(v))
	return " ".join(parts)

func transform_values(t: Transform3D) -> Array:
	# Columns of the basis, then the origin.
	return [t.basis.x.x, t.basis.x.y, t.basis.x.z, t.basis.y.x, t.basis.y.y, t.basis.y.z,
		t.basis.z.x, t.basis.z.y, t.basis.z.z, t.origin.x, t.origin.y, t.origin.z]

func fail(message: String) -> void:
	push_error(message)
	failed = true

# ---- textures: RGBA8 with Godot's mipmaps; their bytes go to textures.bin as Godot holds them ----

func make_texture(name: String, side: int, texel: Callable) -> void:
	var image := Image.create(side, side, false, Image.FORMAT_RGBA8)
	for y in side:
		for x in side:
			image.set_pixel(x, y, texel.call(x, y))
	image.generate_mipmaps()
	lines.append("texture %s kind 2d format %d %s size %d %d 1 mipmaps 1 images 1 %d %d" % [name, image.get_format(),
		kFormatRgba8, side, side, blob.size(), image.get_data().size()])
	blob.append_array(image.get_data())
	textures[name] = ImageTexture.create_from_image(image)

func checker(x: int, y: int) -> Color:
	return Color(0.85, 0.85, 0.8) if (x / 8 + y / 8) % 2 == 0 else Color(0.2, 0.35, 0.6)

func albedo_alpha(x: int, y: int) -> Color:
	return Color(0.95, 0.55, 0.2, 0.5 + 0.5 * sin(TAU * x / 32.0) * cos(TAU * y / 32.0))

func normal(x: int, y: int) -> Color:
	# A field of bumps, sin(x) sin(y), as an OpenGL normal map (Y up).
	var k := TAU / 16.0
	var n := Vector3(-k * cos(k * x) * sin(k * y), -k * sin(k * x) * cos(k * y), 1.0).normalized()
	return Color(n.x * 0.5 + 0.5, n.y * 0.5 + 0.5, n.z * 0.5 + 0.5)

func height(x: int, y: int) -> Color:
	var h := 0.5 + 0.5 * cos(TAU * Vector2(x - 32, y - 32).length() / 16.0)
	return Color(h, h, h)

func orm(x: int, y: int) -> Color:
	# Occlusion, roughness and metallic: a vertical ramp, stripes, a coarse checker.
	return Color(0.4 + 0.6 * y / 63.0, 0.15 if (x / 8) % 2 == 0 else 0.85, 1.0 if (x / 16 + y / 16) % 2 == 0 else 0.0)

func emission(x: int, y: int) -> Color:
	var ring := 1.0 if fmod(Vector2(x - 32, y - 32).length() / 12.0, 1.0) < 0.3 else 0.0
	return Color(ring, 0.6 * ring, 0.2 * ring)

func mask(x: int, _y: int) -> Color:
	var m := smoothstep(24.0, 40.0, x)
	return Color(m, m, m)

func detail_albedo(x: int, y: int) -> Color:
	return Color(0.9, 0.2, 0.2) if (x / 4 + y / 4) % 2 == 0 else Color(0.2, 0.8, 0.3)

func flowmap(x: int, y: int) -> Color:
	# Around the center: the tangent of the circle through the texel.
	var angle := atan2(y - 32.0, x - 32.0) + PI / 2.0
	return Color(cos(angle) * 0.5 + 0.5, sin(angle) * 0.5 + 0.5, 0.0)

func msdf(x: int, y: int) -> Color:
	# A disc's signed distance (inside positive), the same in the three channels: 0.5 on the edge, 8 texels a unit.
	var d := clampf(0.5 - (Vector2(x + 0.5 - 32.0, y + 0.5 - 32.0).length() - 20.0) / 8.0, 0.0, 1.0)
	return Color(d, d, d, 1.0)

# ---- meshes: Godot's primitive arrays, with vertex colors and a second UV set added ----

func add_mesh(name: String, arrays: Array, extra: bool) -> void:
	var positions: Array = []
	for v in arrays[Mesh.ARRAY_VERTEX]:
		positions.append_array([v.x, v.y, v.z])
	var normals: Array = []
	for v in arrays[Mesh.ARRAY_NORMAL]:
		normals.append_array([v.x, v.y, v.z])
	var tangents: Array = Array(arrays[Mesh.ARRAY_TANGENT])
	var uvs: Array = []
	for v in arrays[Mesh.ARRAY_TEX_UV]:
		uvs.append_array([v.x, v.y])
	var indices: PackedStringArray = []
	for i in arrays[Mesh.ARRAY_INDEX]:
		indices.append(str(i))
	lines.append("mesh %s" % name)
	lines.append("positions %d %s" % [positions.size() / 3, floats(positions)])
	lines.append("normals %d %s" % [normals.size() / 3, floats(normals)])
	lines.append("tangents %d %s" % [tangents.size() / 4, floats(tangents)])
	lines.append("uvs %d %s" % [uvs.size() / 2, floats(uvs)])
	if extra:
		var colors := PackedColorArray()
		var uv2s := PackedVector2Array()
		var color_values: Array = []
		var uv2_values: Array = []
		for i in arrays[Mesh.ARRAY_VERTEX].size():
			var n: Vector3 = arrays[Mesh.ARRAY_NORMAL][i]
			var uv: Vector2 = arrays[Mesh.ARRAY_TEX_UV][i]
			var color := Color(0.5 + 0.5 * n.x, 0.5 + 0.5 * n.y, 0.5 + 0.5 * n.z, 1.0)
			colors.append(color)
			uv2s.append(Vector2(uv.y, uv.x))
			# The values Godot holds: 32-bit floats.
			color_values.append_array([colors[i].r, colors[i].g, colors[i].b, colors[i].a])
			uv2_values.append_array([uv2s[i].x, uv2s[i].y])
		arrays[Mesh.ARRAY_COLOR] = colors
		arrays[Mesh.ARRAY_TEX_UV2] = uv2s
		lines.append("colors %d %s" % [colors.size(), floats(color_values)])
		lines.append("uv2s %d %s" % [uv2s.size(), floats(uv2_values)])
	lines.append("indices %d %s" % [indices.size(), " ".join(indices)])
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	meshes[name] = mesh

# ---- materials: settings applied in order through set(), as standard_materials' render.gd applies them ----

func parse_value(text: String):
	var kind := text.get_slice(":", 0)
	var body := text.substr(kind.length() + 1)
	var parts := body.split(",")
	match kind:
		"b":
			return body == "true"
		"i":
			return int(body)
		"f":
			return float(body)
		"c":
			return Color(float(parts[0]), float(parts[1]), float(parts[2]), float(parts[3]))
		"v3":
			return Vector3(float(parts[0]), float(parts[1]), float(parts[2]))
		"t":
			if not textures.has(body):
				fail("no texture " + body)
			return textures.get(body)
	fail("unknown value " + text)
	return null

func make_material(name: String, class_name_: String, settings: String) -> void:
	var material: BaseMaterial3D = ORMMaterial3D.new() if class_name_ == "ORM" else StandardMaterial3D.new()
	for setting in settings.split(" ", false):
		var property := setting.get_slice("=", 0)
		if not property in material:
			fail("%s: no property %s" % [name, property])
		material.set(property, parse_value(setting.substr(property.length() + 1)))
	lines.append("material %s class %s %s" % [name, class_name_, settings])
	materials[name] = material

# ---- instances ----

func place(name: String, mesh: String, material: String, cell: int, t: Transform3D) -> void:
	var instance := MeshInstance3D.new()
	instance.mesh = meshes[mesh]
	instance.material_override = materials[material]
	instance.transform = t
	root3d.add_child(instance)
	lines.append("instance %s mesh %s material %s cell %d transform %s" % [name, mesh, material, cell,
		floats(transform_values(t))])

func cell_center(cell: int) -> Vector3:
	var column := cell % kColumns
	var row := cell / kColumns
	return Vector3(column - (kColumns - 1) / 2.0, (kRows - 1) / 2.0 - row, 0.0)

func _initialize() -> void:
	root3d = Node3D.new()
	root.add_child(root3d)
	lines.append("# Written by render.gd (Godot 4.8) with reference.png; read by Tests/ReferenceSceneTests.cpp.")
	lines.append("viewport %d %d" % [kViewportWidth, kViewportHeight])

	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = kBackground
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = kAmbient
	environment.ambient_light_energy = 1.0
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var world := WorldEnvironment.new()
	world.environment = environment
	root3d.add_child(world)
	lines.append("environment background %s ambient %s ambient_energy %s tonemap linear exposure %s white %s" % [
		floats([kBackground.r, kBackground.g, kBackground.b]), floats([kAmbient.r, kAmbient.g, kAmbient.b]),
		floats([environment.ambient_light_energy]), floats([environment.tonemap_exposure]),
		floats([environment.tonemap_white])])

	make_texture("checker", kTextureSize, checker)
	make_texture("albedo_alpha", kTextureSize, albedo_alpha)
	make_texture("normal", kTextureSize, normal)
	make_texture("height", kTextureSize, height)
	make_texture("orm", kTextureSize, orm)
	make_texture("emission", kTextureSize, emission)
	make_texture("mask", kTextureSize, mask)
	make_texture("detail_albedo", kDetailSize, detail_albedo)
	make_texture("flowmap", kTextureSize, flowmap)
	make_texture("msdf", kTextureSize, msdf)

	var sphere := SphereMesh.new()
	sphere.radius = kSphereRadius
	sphere.height = 2.0 * kSphereRadius
	sphere.radial_segments = 48
	sphere.rings = 24
	add_mesh("sphere", sphere.get_mesh_arrays(), true)
	var quad := QuadMesh.new()
	quad.size = Vector2(kQuadSide, kQuadSide)
	add_mesh("quad", quad.get_mesh_arrays(), true)
	var wall := QuadMesh.new()
	wall.size = kWallSize
	add_mesh("wall", wall.get_mesh_arrays(), false)

	for other in kOtherMaterials:
		make_material(other[0], other[1], other[2])
	for cell in kCells.size():
		var entry: Array = kCells[cell]
		make_material(entry[0], entry[1], entry[3])

	place("wall", "wall", "wall", -1, Transform3D(Basis(), Vector3(0, 0, kWallDepth)))
	for cell in kCells.size():
		var entry: Array = kCells[cell]
		var where: Dictionary = entry[4]
		var center := cell_center(cell)
		var offset: Vector3 = where.get("at", Vector3(0, 0, where.get("z", 0.0)))
		var rotation: Vector3 = where.get("rotation", Vector3.ZERO)
		var basis := Basis.from_euler(rotation * (PI / 180.0)).scaled(where.get("scale", Vector3.ONE))
		place(entry[0], entry[2], entry[0], cell, Transform3D(basis, center + offset))
		for extra in where.get("extra", []):
			place("%s_%s" % [entry[0], extra[0]], extra[1], extra[0], cell,
				Transform3D(Basis().scaled(extra[3]), center + extra[2]))

	var sun := DirectionalLight3D.new()
	sun.light_color = Color(1, 1, 1)
	sun.light_energy = 1.0
	sun.shadow_enabled = true
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
	sun.directional_shadow_max_distance = 25.0
	sun.rotation_degrees = Vector3(-35, -30, 0)
	root3d.add_child(sun)
	lines.append("light directional color %s energy %s specular %s shadow orthogonal max_distance %s bias %s normal_bias %s blur %s transform %s" % [
		floats([1, 1, 1]), floats([sun.light_energy]), floats([sun.light_specular]),
		floats([sun.directional_shadow_max_distance]), floats([sun.shadow_bias]),
		floats([sun.shadow_normal_bias]), floats([sun.shadow_blur]), floats(transform_values(sun.transform))])

	camera = Camera3D.new()
	camera.fov = kFov
	camera.near = 0.05
	camera.far = 100.0
	camera.transform = Transform3D(Basis(), Vector3(0, 0, kDistance))
	root3d.add_child(camera)
	camera.current = true
	lines.append("camera perspective fov %s near %s far %s transform %s" % [floats([camera.fov]),
		floats([camera.near]), floats([camera.far]), floats(transform_values(camera.transform))])

func _process(_delta: float) -> bool:
	frames += 1
	if frames == kFramesBeforeCapture:
		# Each cell's square in the image (its corners at z = 0), which the test compares on its own as well.
		for cell in kCells.size():
			var center := cell_center(cell)
			var a := camera.unproject_position(center + Vector3(-0.5, 0.5, 0.0))
			var b := camera.unproject_position(center + Vector3(0.5, -0.5, 0.0))
			lines.append("cell %d %s rect %d %d %d %d" % [cell, kCells[cell][0], floori(a.x), floori(a.y), ceili(b.x),
				ceili(b.y)])
		var output := OS.get_environment("RUNIC_REFERENCE_OUTPUT")
		var image := root.get_texture().get_image()
		image.convert(Image.FORMAT_RGBA8)
		image.save_png(output)
		# The same pixels unencoded, RGBA8 rows top to bottom, for the C++ test (no PNG decoder).
		var raw := FileAccess.open(output.get_basename() + ".rgba", FileAccess.WRITE)
		raw.store_buffer(image.get_data())
		raw.close()
		var file := FileAccess.open(output.get_base_dir().path_join("scene.txt"), FileAccess.WRITE)
		file.store_string("\n".join(lines) + "\n")
		file.close()
		var bin := FileAccess.open(output.get_base_dir().path_join("textures.bin"), FileAccess.WRITE)
		bin.store_buffer(blob)
		bin.close()
		if failed:
			push_error("render.gd: the scene has errors (above)")
		return true
	return false
