# The pipeline reference's source (IMP-4): a wobbly sphere and a hard-edged box, written as lod_pipeline.glb through
# Godot 4.8's glTF exporter. Run from this folder:
#   <Godot_v4.8-stable_linux.x86_64> --headless --path . --script make_glb.gd
# then import it (lod_pipeline.glb.import holds the settings) and run dump_import.gd; README.md says how.
extends SceneTree

const OUTPUT := "lod_pipeline.glb"


func sphere(segments: int, rings: int, radius: float, wobble: float) -> Array:
	var positions := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	for ring in range(rings + 1):
		var theta := PI * ring / rings
		for segment in range(segments + 1):
			var phi := TAU * segment / segments
			var n := Vector3(sin(theta) * cos(phi), cos(theta), sin(theta) * sin(phi))
			var r := radius + wobble * sin(5.0 * theta) * cos(7.0 * phi)
			positions.push_back(n * r)
			normals.push_back(n)
			uvs.push_back(Vector2(float(segment) / segments, float(ring) / rings))
	var indices := PackedInt32Array()
	for ring in range(rings):
		for segment in range(segments):
			var a := ring * (segments + 1) + segment
			var b := a + segments + 1
			indices.append_array([a, b, a + 1, a + 1, b, b + 1])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = positions
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	return arrays


func box(cells: int) -> Array:
	var positions := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	var faces := [
		[Vector3(1, 0, 0), Vector3(0, 0, -1), Vector3(0, 1, 0)],
		[Vector3(-1, 0, 0), Vector3(0, 0, 1), Vector3(0, 1, 0)],
		[Vector3(0, 1, 0), Vector3(1, 0, 0), Vector3(0, 0, -1)],
		[Vector3(0, -1, 0), Vector3(1, 0, 0), Vector3(0, 0, 1)],
		[Vector3(0, 0, 1), Vector3(1, 0, 0), Vector3(0, 1, 0)],
		[Vector3(0, 0, -1), Vector3(-1, 0, 0), Vector3(0, 1, 0)],
	]
	for face in faces:
		var base := positions.size()
		for y in range(cells + 1):
			for x in range(cells + 1):
				var s := float(x) / cells * 2.0 - 1.0
				var t := float(y) / cells * 2.0 - 1.0
				positions.push_back(face[0] + face[1] * s + face[2] * t + face[0] * 0.03 * sin(3.0 * s) * cos(2.0 * t))
				normals.push_back(face[0])
				uvs.push_back(Vector2(float(x) / cells, float(y) / cells))
		for y in range(cells):
			for x in range(cells):
				var a: int = base + y * (cells + 1) + x
				var b: int = a + cells + 1
				indices.append_array([a, a + 1, b, a + 1, b + 1, b])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = positions
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	return arrays


func node(name: String, arrays: Array, position: Vector3) -> MeshInstance3D:
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var instance := MeshInstance3D.new()
	instance.name = name
	instance.mesh = mesh
	instance.position = position
	return instance


func _initialize() -> void:
	var root := Node3D.new()
	root.name = "LodPipeline"
	var sphere_node := node("WobblySphere", sphere(64, 32, 1.0, 0.06), Vector3.ZERO)
	var box_node := node("HardBox", box(16), Vector3.ZERO)
	root.add_child(sphere_node)
	root.add_child(box_node)
	sphere_node.owner = root
	box_node.owner = root
	var document := GLTFDocument.new()
	var state := GLTFState.new()
	var error := document.append_from_scene(root, state)
	if error == OK:
		error = document.write_to_filesystem(state, OUTPUT)
	print("%s: %s" % [OUTPUT, error_string(error)])
	root.free()
	quit()
