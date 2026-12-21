#version 450

// Dual Kawase blur, last step
// Upsamples the first level of the pyramid straight into the frame, inside
// the window's box with rounded corners.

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

// Fraction of a pixel inside a shape (approximated by a straight line within
// the pixel)
// - dist is from the center of the pixel to the boundary of the shape
// - n is the unit vector perpendicular to the boundary curve of the shape
float coverage(float dist, vec2 n) {
    n = abs(n);
    float d0 = 0.5 * abs(n.x - n.y);
    float d1 = 0.5 * (n.x + n.y);
    float d = abs(dist);
    float area;
    if (d <= d0) {
        area = 0.5 + d / max(n.x, n.y);
    } else if (d < d1) {
        area = 1.0 - (d1 - d) * (d1 - d) / (2.0 * n.x * n.y);
    } else {
        area = 1.0;
    }
    return dist < 0.0 ? 1.0 - area : area;
}

// p is in texels of the source
vec4 tap(vec2 p) {
	return textureLod(tex, p / data.src_size, 0);
}

// How much of the pixel is inside the rounded box, same as texture.frag
float box_coverage() {
	vec2 pos = vec2(gl_FragCoord);
	vec2 rel = pos.xy - data.box.xy;
	float width, height;
	if (data.flip_x) {
		rel.x = data.box.z - rel.x;
	}
	if (data.flip_y) {
		rel.y = data.box.w - rel.y;
	}
	if (data.swap_xy) {
		rel = rel.yx;
		width = data.box.w;
		height = data.box.z;
	} else {
		width = data.box.z;
		height = data.box.w;
	}
	if (data.radius_top > 0.0) {
		if (rel.x < data.radius_top + 0.5) {
			if (rel.y < data.radius_top + 0.5) {
				vec2 p = rel - vec2(data.radius_top);
				float r = length(p);
				if (r > data.radius_top - 1.0) {
					return coverage(data.radius_top - r, p / r);
				}
			}
		} else if (rel.x > width - (data.radius_top + 0.5)) {
			if (rel.y < data.radius_top + 0.5) {
				vec2 p = rel - vec2(width - data.radius_top, data.radius_top);
				float r = length(p);
				if (r > data.radius_top - 1.0) {
					return coverage(data.radius_top - r, p / r);
				}
			}
		}
	}
	if (data.radius_bottom > 0.0) {
		if (rel.x < data.radius_bottom + 0.5) {
			if (rel.y > height - (data.radius_bottom + 0.5)) {
				vec2 p = rel - vec2(data.radius_bottom, height - data.radius_bottom);
				float r = length(p);
				if (r > data.radius_bottom - 1.0) {
					return coverage(data.radius_bottom - r, p / r);
				}
			}
		} else if (rel.x > width - (data.radius_bottom + 0.5)) {
			if (rel.y > height - (data.radius_bottom + 0.5)) {
				vec2 p = rel - vec2(width - data.radius_bottom, height - data.radius_bottom);
				float r = length(p);
				if (r > data.radius_bottom - 1.0) {
					return coverage(data.radius_bottom - r, p / r);
				}
			}
		}
	}
	return 1.0;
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

	float k = data.alpha * box_coverage();
	out_color = vec4(sum.rgb / 12.0 * k, k);
}
