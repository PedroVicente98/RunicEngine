// A 3D texture's four slices in a 2 x 2 grid. The texture scene (REN-6 checkpoint 1, step 7).
shader_type spatial;
render_mode unshaded, cull_disabled;

uniform sampler3D tex : source_color, filter_nearest, repeat_disable;

void fragment() {
	vec2 cell = floor(UV * 2.0);
	float slice = cell.x + 2.0 * cell.y;
	ALBEDO = texture(tex, vec3(fract(UV * 2.0), (slice + 0.5) / 4.0)).rgb;
}
