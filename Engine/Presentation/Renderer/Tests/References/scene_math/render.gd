# The scene math's reference (REN-6 checkpoint 2, step 1): Godot 4.8's own Projection, Transform3D, Basis, Plane,
# Vector3, AABB and Geometry3D functions that the scene cull calls, on a set of inputs, every number written as its 32
# bits in hex, so that Tests/SceneMathTests.cpp checks the Renderer's SceneMath against Godot bit for bit (D157).
# Writes math_reference.txt: one line per case, its kind, its inputs, "=", its outputs. A bool is 0 or 1; a projection
# is its 16 numbers, column by column; a transform its basis columns x, y and z, then its origin; a plane its normal,
# then d; a box its position, then its size.
extends SceneTree

const kReference := "res://math_reference.txt"

var lines: PackedStringArray = []

func bits(x: float) -> String:
	var bytes := PackedFloat32Array([x]).to_byte_array()
	return "%08x" % bytes.decode_u32(0)

func emit(kind: String, inputs: Array, outputs: Array) -> void:
	var text: PackedStringArray = [kind]
	for value in inputs:
		text.append(bits(value))
	text.append("=")
	for value in outputs:
		text.append(bits(value))
	lines.append(" ".join(text))

func vec3(v: Vector3) -> Array:
	return [v.x, v.y, v.z]

func plane(p: Plane) -> Array:
	return [p.normal.x, p.normal.y, p.normal.z, p.d]

func box(b: AABB) -> Array:
	return vec3(b.position) + vec3(b.size)

func basis(b: Basis) -> Array:
	return vec3(b.x) + vec3(b.y) + vec3(b.z)

func xform(t: Transform3D) -> Array:
	return basis(t.basis) + vec3(t.origin)

func projection(m: Projection) -> Array:
	var out := []
	for c in 4:
		var column: Vector4 = m[c]
		out.append_array([column.x, column.y, column.z, column.w])
	return out

func flag(value: bool) -> float:
	return 1.0 if value else 0.0

# The values the cull reads from a projection: its numbers, fov, near, far, aspect, LOD multiplier, half extents and
# whether it is orthogonal.
func projection_values(m: Projection) -> Array:
	var half := m.get_viewport_half_extents()
	return projection(m) + [m.get_fov(), m.get_z_near(), m.get_z_far(), m.get_aspect(), m.get_lod_multiplier(),
			half.x, half.y, flag(m.is_orthogonal())]

# get_projection_planes(t) and get_endpoints(t), from the calls scripts can reach: each plane is
# t.xform(get_projection_plane(i)); each endpoint is where three of get_projection_planes(Transform3D())'s planes meet,
# moved by t (projection.cpp).
func planes_of(m: Projection, t: Transform3D) -> Array:
	var out := []
	for i in 6:
		out.append(t * m.get_projection_plane(i))
	return out

func endpoints_of(m: Projection, t: Transform3D) -> Array:
	var planes := planes_of(m, Transform3D())
	var intersections := [
		[Projection.PLANE_FAR, Projection.PLANE_LEFT, Projection.PLANE_TOP],
		[Projection.PLANE_FAR, Projection.PLANE_LEFT, Projection.PLANE_BOTTOM],
		[Projection.PLANE_FAR, Projection.PLANE_RIGHT, Projection.PLANE_TOP],
		[Projection.PLANE_FAR, Projection.PLANE_RIGHT, Projection.PLANE_BOTTOM],
		[Projection.PLANE_NEAR, Projection.PLANE_LEFT, Projection.PLANE_TOP],
		[Projection.PLANE_NEAR, Projection.PLANE_LEFT, Projection.PLANE_BOTTOM],
		[Projection.PLANE_NEAR, Projection.PLANE_RIGHT, Projection.PLANE_TOP],
		[Projection.PLANE_NEAR, Projection.PLANE_RIGHT, Projection.PLANE_BOTTOM],
	]
	var out := []
	for corner in intersections:
		var a: Plane = planes[corner[0]]
		var point: Vector3 = a.intersect_3(planes[corner[1]], planes[corner[2]])
		out.append_array(vec3(t * point))
	return out

func cameras() -> Array:
	return [
		Transform3D(),
		Transform3D(Basis.from_euler(Vector3(-0.35, 0.8, 0.05)), Vector3(12.5, 3.25, -40.75)),
		Transform3D(Basis.from_euler(Vector3(0.2, -2.1, 0.0)), Vector3(-1500.125, 80.5, 2048.0625)),
	]

func _initialize() -> void:
	var perspectives := [
		[75.0, 16.0 / 9.0, 0.05, 4000.0, false],
		[75.0, 16.0 / 9.0, 0.05, 4000.0, true],
		[90.0, 0.5, 5.0, 15.0, false],
		[47.0, 2.5, 0.9, 14.0, true],
		[120.0, 1.7320508, 0.8, 10.0, true],
		[37.5, 4.0 / 3.0, 0.1, 500.0, false],
		[90.0, 1.0, 0.01, 25.0, false],
		[60.0, 1.0, 0.05, 30.0, false],
	]
	var projections := []
	for p in perspectives:
		var m := Projection.create_perspective(p[0], p[1], p[2], p[3], p[4])
		projections.append(m)
		emit("perspective", [p[0], p[1], p[2], p[3], flag(p[4])], projection_values(m))

	for p in [[90.0, 0.5], [75.0, 0.5625], [60.0, 1.2], [47.0, 0.4], [120.0, 1.0 / 1.7320508]]:
		emit("fovy", p, [Projection.get_fovy(p[0], p[1])])

	for p in [[15.0, 20.0, 10.0, 12.0, 5.0, 15.0], [-2.0, 3.0, -0.5, 1.5, 1.2, 15.0], [-7.0, 2.0, 2.5, 5.5, 0.5, 6.0],
			[-3.3, 3.3, -1.7, 1.7, 0.0, 123.456]]:
		var m := Projection.create_orthogonal(p[0], p[1], p[2], p[3], p[4], p[5])
		projections.append(m)
		emit("orthogonal", p, projection_values(m))

	for p in [[10.0, 16.0 / 9.0, 0.05, 100.0, false], [10.0, 16.0 / 9.0, 0.05, 100.0, true], [2.5, 0.75, 1.0, 20.0, false]]:
		var m := Projection.create_orthogonal_aspect(p[0], p[1], p[2], p[3], p[4])
		emit("orthogonal_aspect", [p[0], p[1], p[2], p[3], flag(p[4])], projection_values(m))

	for p in [[15.0, 20.0, 10.0, 12.0, 5.0, 15.0], [-1.2, 0.7, -0.4, 0.9, 0.5, 50.0]]:
		var m := Projection.create_frustum(p[0], p[1], p[2], p[3], p[4], p[5])
		projections.append(m)
		emit("frustum", p, projection_values(m))

	for p in [[1.0, 4.0 / 3.0, Vector2(0.5, -0.25), 0.5, 50.0, true], [2.0, 1.5, Vector2(-0.5, 2.0), 2.0, 12.0, false],
			[1.0, 4.0 / 3.0, Vector2(0.5, -0.25), 0.5, 50.0, false]]:
		var m := Projection.create_frustum_aspect(p[0], p[1], p[2], p[3], p[4], p[5])
		emit("frustum_aspect", [p[0], p[1], p[2].x, p[2].y, p[3], p[4], flag(p[5])], projection_values(m))

	for m in projections:
		for t in cameras():
			var outputs := []
			for each in planes_of(m, t):
				outputs.append_array(plane(each))
			outputs.append_array(endpoints_of(m, t))
			emit("planes", projection(m) + xform(t), outputs)
			var points := Geometry3D.compute_convex_mesh_points(planes_of(m, t))
			var flat := []
			for point in points:
				flat.append_array(vec3(point))
			var inputs := []
			for each in planes_of(m, t):
				inputs.append_array(plane(each))
			emit("convex_points", inputs, flat)

	var transforms := cameras() + [
		Transform3D(Basis(Vector3(1.5, 0.25, -0.5), Vector3(-0.3, 2.0, 0.1), Vector3(0.2, -0.4, 0.75)),
				Vector3(3.0, -2.0, 7.5)),
		Transform3D(Basis.from_euler(Vector3(1.1, 0.3, -0.6)).scaled(Vector3(2.0, 0.5, 3.0)), Vector3(-6.25, 0.0, 19.0)),
	]
	for t in transforms:
		var point := Vector3(1.25, -3.5, 8.0)
		var a_plane := Plane(Vector3(0.6, 0.0, 0.8), 2.5)
		var a_box := AABB(Vector3(-1.0, 0.5, -2.25), Vector3(2.0, 3.5, 0.75))
		emit("xform", xform(t) + vec3(point) + plane(a_plane) + box(a_box),
				vec3(t * point) + plane(t * a_plane) + box(t * a_box))
		emit("inverse", xform(t), xform(t.affine_inverse()) + xform(t.inverse()) + xform(t.orthonormalized()))

	var looks := [
		[Transform3D(), Vector3(0.0, 0.0, -5.0), Vector3(0.0, 1.0, 0.0), false],
		[Transform3D(Basis(), Vector3(2.0, 3.0, 4.0)), Vector3(-7.5, 1.25, 9.0), Vector3(0.0, 1.0, 0.0), false],
		[Transform3D(Basis(), Vector3(2.0, 3.0, 4.0)), Vector3(-7.5, 1.25, 9.0), Vector3(0.1, 0.9, -0.2), true],
		[Transform3D(), Vector3(0.0, 10.0, 0.0), Vector3(0.0, 1.0, 0.0), false],
		[Transform3D(), Vector3(1.0, 0.0, 0.0), Vector3(0.0, 0.0, 1.0), false],
	]
	for look in looks:
		var t: Transform3D = look[0]
		var target: Vector3 = look[1]
		var up: Vector3 = look[2]
		var front: bool = look[3]
		emit("looking_at", xform(t) + vec3(target) + vec3(up) + [flag(front)],
				xform(t.looking_at(target, up, front)) + basis(Basis.looking_at(target - t.origin, up, front)))

	for v in [Vector3(3.0, 4.0, 12.0), Vector3(), Vector3(0.001, 0.002, -0.0007), Vector3(1e20, 1.0, 1.0),
			Vector3(-0.3, 0.7, 0.2)]:
		emit("normalized", vec3(v), vec3(v.normalized()))

	var boxes := [
		[AABB(Vector3(-1.5, 2.0, -2.5), Vector3(4.0, 5.0, 6.0)), 0.25, AABB(Vector3(3.0, -1.0, 0.5), Vector3(1.0, 1.0, 1.0))],
		[AABB(Vector3(-1.5, 2.0, -2.5), Vector3(4.0, 0.0, 0.0)), -0.1, AABB(Vector3(-4.0, 2.5, -2.5), Vector3(0.5, 0.0, 9.0))],
		[AABB(), 0.37, AABB(Vector3(0.1, 0.2, 0.3), Vector3(0.0, 0.0, 0.0))],
		[AABB(Vector3(1000.125, -3.75, 64.0), Vector3(0.3, 12.7, 2.2)), 0.1, AABB(Vector3(999.0, -4.0, 63.0), Vector3(1.0, 1.0, 1.0))],
	]
	for each in boxes:
		var b: AABB = each[0]
		var by: float = each[1]
		var other: AABB = each[2]
		emit("aabb", box(b) + [by] + box(other),
				[flag(b.has_surface()), b.get_longest_axis_size()] + box(b.grow(by)) + box(b.merge(other)))

	var output := FileAccess.open(kReference, FileAccess.WRITE)
	output.store_string("\n".join(lines) + "\n")
	output.close()
	quit()
