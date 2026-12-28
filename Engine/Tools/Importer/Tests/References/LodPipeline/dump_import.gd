# The pipeline reference (IMP-4): what Godot 4.8's scene import made of lod_pipeline.glb. Writes, per mesh and surface,
# the ImporterMesh's arrays as the glTF importer handed them over (before generate_lods), and the imported ArrayMesh's
# final arrays, LODs and shadow mesh (after generate_lods, create_shadow_mesh and optimize_indices). Run from this
# folder after importing: <Godot_v4.8-stable_linux.x86_64> --headless --path . --script dump_import.gd
# Layout as make_lods.gd's (little-endian blobs), magic "RLPI"; one case per mesh node, by the node's name.
extends SceneTree

const SOURCE := "res://lod_pipeline.glb"
const OUTPUT := "lod_pipeline.bin"
const VERSION := 1

var file: FileAccess


func put_string(s: String) -> void:
	var bytes := s.to_utf8_buffer()
	file.store_32(bytes.size())
	file.store_buffer(bytes)


func put_blob(tag: String, bytes: PackedByteArray) -> void:
	put_string(tag)
	file.store_32(bytes.size())
	file.store_buffer(bytes)


func put_int(tag: String, value: int) -> void:
	put_blob(tag, PackedInt32Array([value]).to_byte_array())


# The arrays the LOD steps read, under a prefix. The final mesh's tangents are left out: the RenderingServer adds them to
# any surface with normals ("We must use tangents if using normals"), after the ImporterMesh steps.
func put_arrays(prefix: String, arrays: Array, server_tangents: bool = false) -> void:
	put_blob(prefix + "positions", PackedVector3Array(arrays[Mesh.ARRAY_VERTEX]).to_byte_array())
	if arrays[Mesh.ARRAY_NORMAL] != null:
		put_blob(prefix + "normals", PackedVector3Array(arrays[Mesh.ARRAY_NORMAL]).to_byte_array())
	if arrays[Mesh.ARRAY_TEX_UV] != null:
		put_blob(prefix + "uvs", PackedVector2Array(arrays[Mesh.ARRAY_TEX_UV]).to_byte_array())
	for other in [Mesh.ARRAY_TANGENT, Mesh.ARRAY_COLOR, Mesh.ARRAY_TEX_UV2, Mesh.ARRAY_BONES, Mesh.ARRAY_WEIGHTS]:
		if arrays[other] != null and not (server_tangents and other == Mesh.ARRAY_TANGENT):
			push_error("unexpected array %d" % other)
	put_blob(prefix + "indices", PackedInt32Array(arrays[Mesh.ARRAY_INDEX]).to_byte_array())


# A surface's LODs as the RenderingServer holds them: edge length and 16- or 32-bit indices.
func put_lods(prefix: String, mesh: Mesh, surface: int) -> void:
	var data: Dictionary = RenderingServer.mesh_get_surface(mesh.get_rid(), surface)
	var lods: Array = data.get("lods", [])
	put_int(prefix + "lod_count", lods.size())
	var wide: bool = data["vertex_count"] > 65536
	for i in range(lods.size()):
		put_blob(prefix + "lod%d_distance" % i, PackedFloat32Array([lods[i]["edge_length"]]).to_byte_array())
		var bytes: PackedByteArray = lods[i]["index_data"]
		var indices := PackedInt32Array()
		var count := bytes.size() / (4 if wide else 2)
		for k in range(count):
			indices.push_back(bytes.decode_u32(k * 4) if wide else bytes.decode_u16(k * 2))
		put_blob(prefix + "lod%d_indices" % i, indices.to_byte_array())


func find_meshes(node: Node, into: Dictionary) -> void:
	if node is MeshInstance3D:
		into[String(node.name)] = node.mesh
	for child in node.get_children():
		find_meshes(child, into)


func _initialize() -> void:
	var document := GLTFDocument.new()
	var state := GLTFState.new()
	if document.append_from_file(SOURCE, state) != OK:
		push_error("cannot read " + SOURCE)
		quit(1)
		return
	var scene: Node = load(SOURCE).instantiate()
	var imported := {}
	find_meshes(scene, imported)

	file = FileAccess.open(OUTPUT, FileAccess.WRITE)
	file.store_buffer("RLPI".to_ascii_buffer())
	file.store_32(VERSION)
	var mesh_nodes := []
	for gltf_node: GLTFNode in state.nodes:
		if gltf_node.mesh >= 0:
			mesh_nodes.push_back(gltf_node)
	file.store_32(mesh_nodes.size())
	for gltf_node: GLTFNode in mesh_nodes:
		var source: ImporterMesh = state.meshes[gltf_node.mesh].mesh
		var name := gltf_node.original_name
		var final_mesh: ArrayMesh = imported[name]
		put_string(name)
		put_int("surfaces", source.get_surface_count())
		for s in range(source.get_surface_count()):
			var prefix := "s%d_" % s
			put_arrays(prefix + "in_", source.get_surface_arrays(s))
			put_arrays(prefix + "out_", final_mesh.surface_get_arrays(s), true)
			put_lods(prefix + "out_", final_mesh, s)
			var shadow: ArrayMesh = final_mesh.shadow_mesh
			put_int(prefix + "shadow", 1 if shadow != null else 0)
			if shadow != null:
				var shadow_arrays := shadow.surface_get_arrays(s)
				put_blob(prefix + "shadow_positions", PackedVector3Array(shadow_arrays[Mesh.ARRAY_VERTEX]).to_byte_array())
				put_blob(prefix + "shadow_indices", PackedInt32Array(shadow_arrays[Mesh.ARRAY_INDEX]).to_byte_array())
				put_lods(prefix + "shadow_", shadow, s)
			print("%s surface %d: %d LODs" % [name, s, RenderingServer.mesh_get_surface(final_mesh.get_rid(), s).get("lods", []).size()])
		put_string("end")
	file.close()
	scene.free()
	quit()
