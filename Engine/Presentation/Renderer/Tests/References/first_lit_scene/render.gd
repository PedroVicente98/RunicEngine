# REN-3's reference scene: a unit cube on a 10 m checkered plane under a sun with an orthogonal shadow, seen by a
# perspective camera. Renders it, saves the viewport as reference.png (and its raw
# pixels as reference.rgba), and writes scene.txt: every number the Runic
# test needs to build the same scene (mesh arrays, transforms, the camera, the light, the environment, the materials).
extends SceneTree

const kFramesBeforeCapture := 8
const kCheckerSize := 8
var frames := 0
var lines: PackedStringArray = []

func floats(values: Array) -> String:
	var parts: PackedStringArray = []
	for v in values:
		parts.append(String.num_scientific(v))
	return " ".join(parts)

func transform_values(t: Transform3D) -> Array:
	# Columns of the basis, then the origin.
	return [t.basis.x.x, t.basis.x.y, t.basis.x.z, t.basis.y.x, t.basis.y.y, t.basis.y.z,
		t.basis.z.x, t.basis.z.y, t.basis.z.z, t.origin.x, t.origin.y, t.origin.z]

func add_mesh(name: String, mesh: PrimitiveMesh, material: String, t: Transform3D) -> void:
	var arrays := mesh.surface_get_arrays(0)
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
	lines.append("mesh %s material %s transform %s" % [name, material, floats(transform_values(t))])
	lines.append("positions %d %s" % [positions.size() / 3, floats(positions)])
	lines.append("normals %d %s" % [normals.size() / 3, floats(normals)])
	lines.append("tangents %d %s" % [tangents.size() / 4, floats(tangents)])
	lines.append("uvs %d %s" % [uvs.size() / 2, floats(uvs)])
	lines.append("indices %d %s" % [indices.size(), " ".join(indices)])

func make_material(name: String, albedo: Color, texture: Texture2D, uv_scale: float) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	material.shader = load("res://lit.gdshader")
	material.set_shader_parameter("albedo", albedo)
	material.set_shader_parameter("uv_scale", uv_scale)
	if texture:
		material.set_shader_parameter("albedo_texture", texture)
	lines.append("material %s shader lit.gdshader albedo %s uv_scale %s texture %s" % [name,
		floats([albedo.r, albedo.g, albedo.b, albedo.a]), floats([uv_scale]),
		"checker.png" if texture else "none"])
	return material

func _initialize() -> void:
	var root3d := Node3D.new()
	root.add_child(root3d)
	lines.append("# Written by render.gd (Godot 4.7.2) with reference.png; read by Tests/SceneRendererTests.cpp.")
	lines.append("viewport 640 360")

	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color(0.3, 0.4, 0.5)
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0.2, 0.2, 0.2)
	environment.ambient_light_energy = 1.0
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var world := WorldEnvironment.new()
	world.environment = environment
	root3d.add_child(world)
	lines.append("environment background %s ambient %s ambient_energy %s tonemap linear exposure %s white %s" % [
		floats([0.3, 0.4, 0.5]), floats([0.2, 0.2, 0.2]), floats([1.0]),
		floats([environment.tonemap_exposure]), floats([environment.tonemap_white])])

	# An 8 x 8 checker, two grays, sampled nearest with repeat.
	var checker := Image.load_from_file("res://checker.png")
	checker.convert(Image.FORMAT_RGBA8)
	var checker_texture := ImageTexture.create_from_image(checker)
	var texels: PackedStringArray = []
	for b in checker.get_data():
		texels.append(str(b))
	lines.append("texture checker.png %d %d %s" % [checker.get_width(), checker.get_height(), " ".join(texels)])

	var plane_mesh := PlaneMesh.new()
	plane_mesh.size = Vector2(10, 10)
	var plane := MeshInstance3D.new()
	plane.mesh = plane_mesh
	plane.material_override = make_material("ground", Color(1, 1, 1), checker_texture, 4.0)
	root3d.add_child(plane)
	add_mesh("plane", plane_mesh, "ground", plane.transform)

	var cube_mesh := BoxMesh.new()
	cube_mesh.size = Vector3(1, 1, 1)
	var cube := MeshInstance3D.new()
	cube.mesh = cube_mesh
	cube.material_override = make_material("red", Color(0.8, 0.25, 0.2), null, 1.0)
	cube.position = Vector3(0, 0.5, 0)
	root3d.add_child(cube)
	add_mesh("cube", cube_mesh, "red", cube.transform)

	var sun := DirectionalLight3D.new()
	sun.light_color = Color(1, 1, 1)
	sun.light_energy = 1.0
	sun.shadow_enabled = true
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
	sun.directional_shadow_max_distance = 20.0
	sun.rotation_degrees = Vector3(-50, -60, 0)
	root3d.add_child(sun)
	lines.append("light directional color %s energy %s specular %s shadow orthogonal max_distance %s bias %s normal_bias %s blur %s transform %s" % [
		floats([1, 1, 1]), floats([sun.light_energy]), floats([sun.light_specular]),
		floats([sun.directional_shadow_max_distance]), floats([sun.shadow_bias]),
		floats([sun.shadow_normal_bias]), floats([sun.shadow_blur]), floats(transform_values(sun.transform))])

	var camera := Camera3D.new()
	camera.fov = 60.0
	camera.near = 0.05
	camera.far = 100.0
	var eye := Vector3(3, 3, 4)
	camera.transform = Transform3D(Basis.looking_at(Vector3(0, 0.5, 0) - eye, Vector3.UP), eye)
	root3d.add_child(camera)
	camera.current = true
	lines.append("camera perspective fov %s near %s far %s transform %s" % [floats([camera.fov]),
		floats([camera.near]), floats([camera.far]), floats(transform_values(camera.transform))])

func _process(_delta: float) -> bool:
	frames += 1
	if frames == kFramesBeforeCapture:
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
		return true
	return false
