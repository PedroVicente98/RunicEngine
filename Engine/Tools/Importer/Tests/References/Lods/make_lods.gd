# The LOD reference (IMP-4): fixed meshes through Godot 4.8's ImporterMesh.generate_lods, the arrays in and the LODs out,
# into one file the Importer's tests read. Run from this folder:
#   <Godot_v4.8-stable_linux.x86_64> --headless --path . --script make_lods.gd
# Layout (little-endian): "RLOD", u32 version, u32 case count; per case a u32-length name, then blobs, each a u32-length
# tag, a u32 byte count and the bytes, until the tag "end". Floats are 32-bit, as Godot stores them.
extends SceneTree

const OUTPUT := "lods.bin"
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


func floats(values: Array) -> PackedByteArray:
	return PackedFloat32Array(values).to_byte_array()


func sphere(segments: int, rings: int, radius: float, wobble: float) -> Dictionary:
	var positions := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var colors := PackedColorArray()
	for ring in range(rings + 1):
		var theta := PI * ring / rings
		for segment in range(segments + 1):
			var phi := TAU * segment / segments
			var n := Vector3(sin(theta) * cos(phi), cos(theta), sin(theta) * sin(phi))
			var r := radius + wobble * sin(5.0 * theta) * cos(7.0 * phi)
			positions.push_back(n * r)
			normals.push_back(n)
			uvs.push_back(Vector2(float(segment) / segments, float(ring) / rings))
			colors.push_back(Color(float(segment) / segments, float(ring) / rings, 0.5, 1.0))
	var indices := PackedInt32Array()
	for ring in range(rings):
		for segment in range(segments):
			var a := ring * (segments + 1) + segment
			var b := a + segments + 1
			indices.append_array([a, b, a + 1, a + 1, b, b + 1])
	return {"positions": positions, "normals": normals, "uvs": uvs, "colors": colors, "indices": indices}


# A gently curved grid; the left half's uvs are mirrored, and its tangents say so (w = -1).
func grid(cells: int, size: float) -> Dictionary:
	var positions := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var uv2s := PackedVector2Array()
	var tangents := PackedFloat32Array()
	for z in range(cells + 1):
		for x in range(cells + 1):
			var px := size * (float(x) / cells - 0.5)
			var pz := size * (float(z) / cells - 0.5)
			positions.push_back(Vector3(px, 0.1 * sin(px) * cos(pz), pz))
			normals.push_back(Vector3(-0.1 * cos(px) * cos(pz), 1.0, 0.1 * sin(px) * sin(pz)).normalized())
			var mirrored := x < cells / 2
			var u := float(x) / cells
			uvs.push_back(Vector2(1.0 - u if mirrored else u, float(z) / cells))
			uv2s.push_back(Vector2(u * 0.5, float(z) / cells * 0.5))
			tangents.append_array([1.0, 0.0, 0.0, -1.0 if mirrored else 1.0])
	var indices := PackedInt32Array()
	for z in range(cells):
		for x in range(cells):
			var a := z * (cells + 1) + x
			var b := a + cells + 1
			indices.append_array([a, b, a + 1, a + 1, b, b + 1])
	return {"positions": positions, "normals": normals, "uvs": uvs, "uv2s": uv2s, "tangents": tangents, "indices": indices}


func torus(segments: int, sides: int, major: float, minor: float) -> Dictionary:
	var positions := PackedVector3Array()
	for i in range(segments):
		var u := TAU * i / segments
		for j in range(sides):
			var v := TAU * j / sides
			positions.push_back(Vector3((major + minor * cos(v)) * cos(u), minor * sin(v), (major + minor * cos(v)) * sin(u)))
	var indices := PackedInt32Array()
	for i in range(segments):
		for j in range(sides):
			var a := i * sides + j
			var b := ((i + 1) % segments) * sides + j
			var c := ((i + 1) % segments) * sides + (j + 1) % sides
			var d := i * sides + (j + 1) % sides
			indices.append_array([a, b, d, d, b, c])
	return {"positions": positions, "indices": indices}


# A cube of six separate faces, each a grid with its own normal: hard edges.
func box(cells: int) -> Dictionary:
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
				positions.push_back(face[0] + face[1] * s + face[2] * t)
				normals.push_back(face[0])
				uvs.push_back(Vector2(float(x) / cells, float(y) / cells))
		for y in range(cells):
			for x in range(cells):
				var a: int = base + y * (cells + 1) + x
				var b: int = a + cells + 1
				indices.append_array([a, a + 1, b, a + 1, b + 1, b])
	return {"positions": positions, "normals": normals, "uvs": uvs, "indices": indices}


# A grid with small tetrahedra floating above it: components the simplifier may prune.
func islands() -> Dictionary:
	var arrays := grid(48, 8.0)
	arrays.erase("tangents")
	arrays.erase("uv2s")
	var positions: PackedVector3Array = arrays["positions"]
	var normals: PackedVector3Array = arrays["normals"]
	var uvs: PackedVector2Array = arrays["uvs"]
	var indices: PackedInt32Array = arrays["indices"]
	for k in range(24):
		var centre := Vector3(-3.5 + 0.3 * k, 1.0 + 0.05 * k, 0.25 * sin(k))
		var e := 0.02 + 0.002 * k
		var base := positions.size()
		for corner in [Vector3(e, e, e), Vector3(-e, -e, e), Vector3(-e, e, -e), Vector3(e, -e, -e)]:
			positions.push_back(centre + corner)
			normals.push_back(corner.normalized())
			uvs.push_back(Vector2(0.5, 0.5))
		indices.append_array([base, base + 1, base + 2, base, base + 3, base + 1, base, base + 2, base + 3, base + 1, base + 3, base + 2])
	return arrays


# A tube along y, weighted between two bones (or spread over eight).
func tube(segments: int, rings: int, eight: bool) -> Dictionary:
	var positions := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var bones := PackedInt32Array()
	var weights := PackedFloat32Array()
	for ring in range(rings + 1):
		var t := float(ring) / rings
		for segment in range(segments + 1):
			var phi := TAU * segment / segments
			var n := Vector3(cos(phi), 0.0, sin(phi))
			positions.push_back(n * 0.3 + Vector3(0.0, 2.0 * t, 0.0))
			normals.push_back(n)
			uvs.push_back(Vector2(float(segment) / segments, t))
			if eight:
				bones.append_array([0, 1, 2, 3, 0, 0, 0, 0])
				weights.append_array([(1.0 - t) * 0.5, t * 0.5, (1.0 - t) * 0.5, t * 0.5, 0.0, 0.0, 0.0, 0.0])
			else:
				bones.append_array([0, 1, 0, 0])
				weights.append_array([1.0 - t, t, 0.0, 0.0])
	var indices := PackedInt32Array()
	for ring in range(rings):
		for segment in range(segments):
			var a := ring * (segments + 1) + segment
			var b := a + segments + 1
			indices.append_array([a, b, a + 1, a + 1, b, b + 1])
	return {"positions": positions, "normals": normals, "uvs": uvs, "bones": bones, "weights": weights, "indices": indices}


func run_case(name: String, arrays: Dictionary, merge_angle: float, blend: Dictionary = {}, bone_transforms: Array = [], eight_weights: bool = false) -> void:
	var surface := []
	surface.resize(Mesh.ARRAY_MAX)
	var keys := {
		"positions": Mesh.ARRAY_VERTEX, "normals": Mesh.ARRAY_NORMAL, "tangents": Mesh.ARRAY_TANGENT,
		"colors": Mesh.ARRAY_COLOR, "uvs": Mesh.ARRAY_TEX_UV, "uv2s": Mesh.ARRAY_TEX_UV2,
		"bones": Mesh.ARRAY_BONES, "weights": Mesh.ARRAY_WEIGHTS, "indices": Mesh.ARRAY_INDEX,
	}
	for key in arrays:
		surface[keys[key]] = arrays[key]
	var mesh := ImporterMesh.new()
	var blend_shapes := []
	if not blend.is_empty():
		mesh.add_blend_shape("shape")
		var shape := []
		shape.resize(Mesh.ARRAY_MAX)
		shape[Mesh.ARRAY_VERTEX] = blend["positions"]
		blend_shapes.push_back(shape)
	var flags := Mesh.ARRAY_FLAG_USE_8_BONE_WEIGHTS if eight_weights else 0
	mesh.add_surface(Mesh.PRIMITIVE_TRIANGLES, surface, blend_shapes, {}, null, "", flags)
	mesh.generate_lods(merge_angle, 0.0, bone_transforms)

	put_string(name)
	put_blob("merge_angle", floats([merge_angle]))
	put_blob("eight_weights", PackedInt32Array([1 if eight_weights else 0]).to_byte_array())
	put_blob("blend_shapes", PackedInt32Array([blend_shapes.size()]).to_byte_array())
	for key in arrays:
		put_blob(key, arrays[key].to_byte_array())
	var transforms := []
	for xf: Transform3D in bone_transforms:
		for row in range(3):
			transforms.append_array([xf.basis[0][row], xf.basis[1][row], xf.basis[2][row]])
		transforms.append_array([xf.origin.x, xf.origin.y, xf.origin.z])
	if not transforms.is_empty():
		put_blob("bone_transforms", floats(transforms))
	var lods := mesh.get_surface_lod_count(0)
	put_blob("lod_count", PackedInt32Array([lods]).to_byte_array())
	for i in range(lods):
		put_blob("lod%d_distance" % i, floats([mesh.get_surface_lod_size(0, i)]))
		put_blob("lod%d_indices" % i, PackedInt32Array(mesh.get_surface_lod_indices(0, i)).to_byte_array())
	put_string("end")
	print("%s: %d LODs" % [name, lods])


func _initialize() -> void:
	var cases := 11
	file = FileAccess.open(OUTPUT, FileAccess.WRITE)
	file.store_buffer("RLOD".to_ascii_buffer())
	file.store_32(VERSION)
	file.store_32(cases)

	var plain := sphere(48, 24, 1.0, 0.0)
	plain.erase("colors")
	run_case("sphere", plain, 20.0)
	run_case("sphere_colors", sphere(48, 24, 1.0, 0.05), 20.0)
	var flat := torus(64, 24, 1.0, 0.35)
	run_case("torus_without_normals", flat, 20.0)
	run_case("grid_mirrored_tangents", grid(64, 6.0), 20.0)
	run_case("box_hard_edges", box(12), 20.0)
	run_case("box_merge_angle_100", box(12), 100.0)
	run_case("islands", islands(), 20.0)
	var blended := sphere(48, 24, 1.0, 0.0)
	blended.erase("colors")
	var shape := sphere(48, 24, 1.2, 0.1)
	run_case("blend_shape", blended, 20.0, {"positions": shape["positions"]})
	var pose := [Transform3D.IDENTITY, Transform3D(Basis(Vector3(0, 0, 1), deg_to_rad(60.0)), Vector3(0.5, 1.0, 0.0))]
	run_case("skinned", tube(32, 40, false), 20.0, {}, pose)
	var pose8 := pose + [Transform3D(Basis(Vector3(1, 0, 0), deg_to_rad(30.0)), Vector3(0, 0.2, 0)), Transform3D(Basis.IDENTITY.scaled(Vector3(1.2, 1.0, 1.2)), Vector3.ZERO)]
	run_case("skinned_eight_weights", tube(32, 40, true), 20.0, {}, pose8, true)
	run_case("skinned_without_pose", tube(32, 40, false), 20.0)
	file.close()
	quit()
