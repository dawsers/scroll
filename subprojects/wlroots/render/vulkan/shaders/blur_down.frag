#version 450

// Dual Kawase blur, downsample step
// Writes one level of the pyramid from the level above it

layout(set = 0, binding = 0) uniform sampler2D tex;

layout(location = 0) out vec4 out_color;

// struct wlr_vk_frag_blur_pcr_data
layout(push_constant) uniform UBO {
	vec4 box;
	vec2 src_size;
	float size;
	float alpha;
	float radius_top;
	float radius_bottom;
	bool swap_xy;
	bool flip_x;
	bool flip_y;
} data;

// p is in texels of the source
vec4 tap(vec2 p) {
	vec4 color = textureLod(tex, p / data.src_size, 0);
	// The first level reads the frame, which is floating point, and may have
	// any values. Make sure the contents are valid, finite numbers
	color = mix(color, vec4(0.0), isnan(color));
	color = mix(color, vec4(0.0), isinf(color));
	return color;
}

void main() {
	vec2 p = gl_FragCoord.xy * 2.0;
	float s = data.size;

	vec4 sum = tap(p) * 4.0;
	sum += tap(p + vec2(-s, -s));
	sum += tap(p + vec2(s, s));
	sum += tap(p + vec2(s, -s));
	sum += tap(p + vec2(-s, s));

	out_color = sum / 8.0;
}
