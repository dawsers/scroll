#version 450

// Dual Kawase blur, upsample step
// Writes one level of the pyramid from the level below it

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
	return textureLod(tex, p / data.src_size, 0);
}

void main() {
	vec2 p = gl_FragCoord.xy * 0.5;
	float a = data.size / 2.0;
	float d = data.size / 4.0;

	vec4 sum = tap(p + vec2(-a, 0.0));
	sum += tap(p + vec2(-d, d)) * 2.0;
	sum += tap(p + vec2(0.0, a));
	sum += tap(p + vec2(d, d)) * 2.0;
	sum += tap(p + vec2(a, 0.0));
	sum += tap(p + vec2(d, -d)) * 2.0;
	sum += tap(p + vec2(0.0, -a));
	sum += tap(p + vec2(-d, -d)) * 2.0;

	out_color = sum / 12.0;
}
