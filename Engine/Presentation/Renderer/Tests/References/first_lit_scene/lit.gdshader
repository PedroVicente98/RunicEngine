// REN-3's reference material, compiled by Godot 4.7.2 (as a ShaderMaterial) and by Runic from this same file: the
// standard lit model (Burley diffuse, Schlick-GGX specular) with an albedo color times an optional texture.
shader_type spatial;
render_mode blend_mix, depth_draw_opaque, cull_back, diffuse_burley, specular_schlick_ggx;

uniform vec4 albedo : source_color = vec4(1.0);
uniform sampler2D albedo_texture : source_color, filter_nearest, repeat_enable, hint_default_white;
uniform float uv_scale = 1.0;
uniform float roughness : hint_range(0.0, 1.0) = 1.0;
uniform float specular : hint_range(0.0, 1.0) = 0.5;
uniform float metallic : hint_range(0.0, 1.0) = 0.0;

void fragment() {
	vec4 texel = texture(albedo_texture, UV * uv_scale);
	ALBEDO = albedo.rgb * texel.rgb;
	ROUGHNESS = roughness;
	SPECULAR = specular;
	METALLIC = metallic;
}
