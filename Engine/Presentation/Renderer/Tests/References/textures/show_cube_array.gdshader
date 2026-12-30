// A cube map array of two cubes: faces 0 to 2 of the first (top row), faces 3 to 5 of the second (bottom row). The
// texture scene (REN-6 checkpoint 1, step 7).
shader_type spatial;
render_mode unshaded, cull_disabled;

// The direction to a texel of a cube map's face (0 to 5: +X, -X, +Y, -Y, +Z, -Z), from the face's own coordinates in
// 0 to 1, as Vulkan selects a face and its coordinates.
vec3 face_direction(float face, vec2 local) {
	vec2 st = local * 2.0 - 1.0;
	if (face < 0.5) {
		return vec3(1.0, -st.y, -st.x);
	}
	if (face < 1.5) {
		return vec3(-1.0, -st.y, st.x);
	}
	if (face < 2.5) {
		return vec3(st.x, 1.0, st.y);
	}
	if (face < 3.5) {
		return vec3(st.x, -1.0, -st.y);
	}
	if (face < 4.5) {
		return vec3(st.x, -st.y, 1.0);
	}
	return vec3(-st.x, -st.y, -1.0);
}

uniform samplerCubeArray tex : source_color, filter_nearest;

void fragment() {
	vec2 cell = floor(UV * vec2(3.0, 2.0));
	float face = cell.x + 3.0 * cell.y;
	ALBEDO = texture(tex, vec4(face_direction(face, fract(UV * vec2(3.0, 2.0))), cell.y)).rgb;
}
