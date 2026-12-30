// A texture in four squares: its color (left) and its alpha (right), read through its sRGB view (top) and its
// linear view (bottom). The texture scene (REN-6 checkpoint 1, step 7).
shader_type spatial;
render_mode unshaded, cull_disabled;

uniform sampler2D tex_srgb : source_color, filter_nearest, repeat_disable;
uniform sampler2D tex_linear : filter_nearest, repeat_disable;

void fragment() {
	vec2 local = fract(UV * 2.0);
	vec4 srgb_texel = texture(tex_srgb, local);
	vec4 linear_texel = texture(tex_linear, local);
	vec4 texel = UV.y < 0.5 ? srgb_texel : linear_texel;
	ALBEDO = UV.x < 0.5 ? texel.rgb : vec3(texel.a);
}
