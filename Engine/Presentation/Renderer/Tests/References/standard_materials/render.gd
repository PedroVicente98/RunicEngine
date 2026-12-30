# The material resources' reference (REN-6 checkpoint 1, step 6, part 6): for each configuration of
# configurations.txt, the StandardMaterial3D or ORMMaterial3D set through set(), then the shader Godot's BaseMaterial3D
# wrote for it (shader_get_code), the value of each of its uniforms (material_get_param) and the material's property
# list from its Material category on; the next pass a stencil mode makes, likewise. Then a ShaderMaterial of
# groups.gdshader: its property list and the parameters' values and revert values, before and after two are set.
# Writes materials.txt, which Tests/MaterialResourceTests.cpp reads. Scripts cannot call get_shader_rid, so each
# material's inspect_native_shader_code (bound for the editor) hands its shader's RID to the group Godot's shader
# source visualizer joins, deferred: the script's Visualizer stands in it (once the root is in the tree, at the first
# frame) and the dump waits for the calls.
extends SceneTree

const kFramesBeforeDump := 3

class Visualizer extends Node:
	var shaders: Array[RID] = []
	func _inspect_shader(shader_rid: RID) -> void:
		shaders.append(shader_rid)

var lines: PackedStringArray = []
var visualizer := Visualizer.new()
var entries: Array = [] # [name, material], in the order their shaders are inspected
var shader_material: ShaderMaterial
var frames := 0

func value_text(v) -> String:
	match typeof(v):
		TYPE_NIL:
			return "nil"
		TYPE_BOOL:
			return "b:%s" % ("true" if v else "false")
		TYPE_INT:
			return "i:%d" % v
		TYPE_FLOAT:
			return "f:%s" % String.num_scientific(v)
		TYPE_VECTOR2:
			return "v2:%s,%s" % [String.num_scientific(v.x), String.num_scientific(v.y)]
		TYPE_VECTOR2I:
			return "v2i:%d,%d" % [v.x, v.y]
		TYPE_VECTOR3:
			return "v3:%s,%s,%s" % [String.num_scientific(v.x), String.num_scientific(v.y), String.num_scientific(v.z)]
		TYPE_VECTOR4:
			return "v4:%s,%s,%s,%s" % [String.num_scientific(v.x), String.num_scientific(v.y), String.num_scientific(v.z), String.num_scientific(v.w)]
		TYPE_COLOR:
			return "c:%s,%s,%s,%s" % [String.num_scientific(v.r), String.num_scientific(v.g), String.num_scientific(v.b), String.num_scientific(v.a)]
		TYPE_RID:
			return "rid:%s" % ("set" if v.is_valid() else "none")
		TYPE_OBJECT:
			return "object:%s" % ("none" if v == null else v.get_class())
		TYPE_PACKED_FLOAT32_ARRAY:
			var parts: PackedStringArray = []
			for f in v:
				parts.append(String.num_scientific(f))
			return "pf:%s" % ",".join(parts)
	return "type%d" % typeof(v)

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
			var size := body.split("x")
			var image := Image.create(int(size[0]), int(size[1]), false, Image.FORMAT_RGBA8)
			image.fill(Color(1, 1, 1, 1))
			return ImageTexture.create_from_image(image)
	push_error("unknown value " + text)
	return null

func dump_code(shader_rid: RID) -> void:
	var code := RenderingServer.shader_get_code(shader_rid)
	var code_lines := code.split("\n")
	lines.append("code %d" % code_lines.size())
	lines.append_array(code_lines)

func dump_params(material: Material, shader_rid: RID) -> void:
	var uniforms := RenderingServer.get_shader_parameter_list(shader_rid)
	var names: PackedStringArray = []
	for u in uniforms:
		if u["usage"] & (PROPERTY_USAGE_GROUP | PROPERTY_USAGE_SUBGROUP | PROPERTY_USAGE_CATEGORY):
			continue
		names.append(u["name"])
	lines.append("params %d" % names.size())
	for n in names:
		lines.append("param %s %s" % [n, value_text(RenderingServer.material_get_param(material.get_rid(), n))])

func dump_properties(object: Object) -> void:
	var entries: Array = []
	var started := false
	for p in object.get_property_list():
		if p["name"] == "Material" and p["usage"] == PROPERTY_USAGE_CATEGORY:
			started = true
		if p["name"] == "script":
			break
		if started:
			entries.append(p)
	lines.append("properties %d" % entries.size())
	for p in entries:
		lines.append("property %s\t%d\t%s\t%d\t%s\t%d" % [p["name"], p["type"], p["class_name"], p["hint"], p["hint_string"], p["usage"]])

func dump_material(index: int) -> int:
	var name: String = entries[index][0]
	var material: BaseMaterial3D = entries[index][1]
	lines.append("material %s" % name)
	dump_code(visualizer.shaders[index])
	dump_params(material, visualizer.shaders[index])
	dump_properties(material)
	var next_pass := material.next_pass as BaseMaterial3D
	if next_pass:
		lines.append("next_pass priority %d" % next_pass.render_priority)
		dump_code(visualizer.shaders[index + 1])
		dump_params(next_pass, visualizer.shaders[index + 1])
		lines.append("end")
		return index + 2
	lines.append("next_pass none")
	lines.append("end")
	return index + 1

func dump_shader_material() -> void:
	var material := shader_material
	lines.append("shader_material groups.gdshader")
	dump_properties(material)
	for n in ["shader_parameter/plain_value", "shader_parameter/tint", "shader_parameter/steps", "shader_parameter/weights", "shader_parameter/enabled"]:
		lines.append("get %s %s revert %s" % [n, value_text(material.get(n)), value_text(material.property_get_revert(n))])
	material.set_shader_parameter("plain_value", 2.0)
	material.set("shader_parameter/steps", 5)
	lines.append("after_set")
	dump_properties(material)
	for n in ["shader_parameter/plain_value", "shader_parameter/steps"]:
		lines.append("get %s %s revert %s" % [n, value_text(material.get(n)), value_text(material.property_get_revert(n))])
	lines.append("param plain_value %s" % value_text(RenderingServer.material_get_param(material.get_rid(), "plain_value")))
	lines.append("param steps %s" % value_text(RenderingServer.material_get_param(material.get_rid(), "steps")))
	lines.append("end")

func make_materials() -> void:
	visualizer.add_to_group("_native_shader_source_visualizer")
	var file := FileAccess.open("res://configurations.txt", FileAccess.READ)
	while not file.eof_reached():
		var line := file.get_line().strip_edges()
		if line.is_empty() or line.begins_with("#"):
			continue
		var fields := line.split(" ")
		var material: BaseMaterial3D = StandardMaterial3D.new() if fields[1] == "Standard" else ORMMaterial3D.new()
		for i in range(2, fields.size()):
			var setting := fields[i].split("=")
			material.set(setting[0], parse_value(setting[1]))
		entries.append([fields[0], material])
		material.inspect_native_shader_code()
		if material.next_pass:
			entries.append(["", material.next_pass])
			material.next_pass.inspect_native_shader_code()
	shader_material = ShaderMaterial.new()
	shader_material.shader = load("res://groups.gdshader")

func _initialize() -> void:
	root.add_child(visualizer)

func _process(_delta: float) -> bool:
	frames += 1
	if frames == 1:
		make_materials()
	if frames < kFramesBeforeDump:
		return false
	if visualizer.shaders.size() != entries.size():
		push_error("the shader source visualizer heard of %d shaders for %d materials" % [visualizer.shaders.size(), entries.size()])
		return true
	lines.append("# Written by render.gd (Godot %s) from configurations.txt; read by Tests/MaterialResourceTests.cpp." % Engine.get_version_info()["string"])
	var index := 0
	while index < entries.size():
		index = dump_material(index)
	dump_shader_material()
	var out := FileAccess.open("res://materials.txt", FileAccess.WRITE)
	out.store_string("\n".join(lines) + "\n")
	out.close()
	return true
