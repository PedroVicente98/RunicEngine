// A texture with mipmaps in four squares, each repeated so that the sampler picks mipmap 0, 1, 2 and 3 (scale_base
// repeats the texture once per pixel of the quad's side). The texture scene (REN-6 checkpoint 1, step 7).
shader_type spatial;
render_mode unshaded, cull_disabled;

uniform sampler2D tex : source_color, filter_nearest_mipmap, repeat_enable;
uniform float scale_base;

void fragment() {
	vec2 cell = floor(UV * 2.0);
	float level = cell.x + 2.0 * cell.y;
	float scale = scale_base * exp2(level);
	ALBEDO = textureGrad(tex, UV * scale, dFdx(UV) * scale, dFdy(UV) * scale).rgb;
}
