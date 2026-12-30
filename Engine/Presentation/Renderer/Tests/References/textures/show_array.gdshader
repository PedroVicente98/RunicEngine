// A 2D array texture, one layer per third of the quad. The texture scene (REN-6 checkpoint 1, step 7).
shader_type spatial;
render_mode unshaded, cull_disabled;

uniform sampler2DArray tex : source_color, filter_nearest, repeat_disable;

void fragment() {
	float layer = floor(UV.x * 3.0);
	ALBEDO = texture(tex, vec3(fract(UV.x * 3.0), UV.y, layer)).rgb;
}
