// A shader whose uniforms ShaderMaterial lists in groups (render.gd and Tests/MaterialResourceTests.cpp).
shader_type spatial;

uniform float plain_value = 0.5;
uniform vec3 plain_vector = vec3(1.0, 2.0, 3.0);

group_uniforms surface_details;
uniform vec4 tint : source_color = vec4(1.0, 0.5, 0.25, 1.0);
uniform sampler2D detail_map : hint_default_white;

group_uniforms surface_details.fine_tuning;
uniform int steps : hint_range(1, 8) = 3;

group_uniforms LightingModel2D;
uniform float weights[3];

group_uniforms;
uniform bool enabled = true;

void fragment() {
	ALBEDO = tint.rgb * plain_value;
}
