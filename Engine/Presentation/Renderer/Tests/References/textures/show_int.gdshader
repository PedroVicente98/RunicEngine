// An unsigned integer texture: its color (left) and its alpha (right), each value over 65535. The texture scene
// (REN-6 checkpoint 1, step 7).
shader_type spatial;
render_mode unshaded, cull_disabled;

uniform usampler2D tex_int : filter_nearest, repeat_disable;

void fragment() {
	vec2 local = fract(UV * 2.0);
	vec4 texel = vec4(texture(tex_int, local)) / 65535.0;
	ALBEDO = UV.x < 0.5 ? texel.rgb : vec3(texel.a);
}
