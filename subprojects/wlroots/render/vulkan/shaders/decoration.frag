#version 450

layout(location = 0) out vec4 out_color;
layout(binding = 0) uniform UBO {
	bool border;
	bool title_bar;
	bool dim;
	float border_width;
	float border_radius;
	float title_bar_height;
	float title_bar_border_radius;
	bool swap_xy;
	bool flip_x;
	bool flip_y;
	float pad1;
	float pad2;
	vec4 box;
	vec4 border_top;
	vec4 border_bottom;
	vec4 border_left;
	vec4 border_right;
	vec4 title_bar_color;
	vec4 dim_color;
	vec4 pad3;
} data;

#define SQRT1_2 0.70710678118654752440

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

// - p is the position relative to the center of the corner
// - r the radius of the inner border
// - bw the border width
// - horizontal and vertical are the colors of the two sides
vec4 circumference(vec2 p, float r, float bw, vec4 horizontal, vec4 vertical) {
    float d = length(p);
    vec2 n = p / d;
    float inner = coverage(r - d, n);
    float outer = coverage(r + bw - d, n);
    // The two sides meet at the diagonal
    vec2 ap = abs(p);
    vec4 c = mix(vertical, horizontal, coverage((ap.y - ap.x) * SQRT1_2, vec2(SQRT1_2)));
    vec4 color = c * (outer - inner);
	if (data.dim) {
		color += data.dim_color * inner;
	}
	return color;
}

void main() {
    vec2 pos = vec2(gl_FragCoord);
    float title_height;
    float r0, r1;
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
    if (data.title_bar) {
        title_height = floor(data.title_bar_height + 0.5);
        r0 = 0.0;
        if (rel.y < title_height) {
            // Here, account for radius
            if (data.title_bar_border_radius > 0.0) {
                vec2 p;
                if (rel.x < data.title_bar_border_radius + 0.5) {
                    if (rel.y < data.title_bar_border_radius + 0.5) {
                        p = rel - vec2(data.title_bar_border_radius);
                        float r = length(p);
                        if (r > data.title_bar_border_radius - 1.0) {
                            out_color = data.title_bar_color * coverage(data.title_bar_border_radius - r, p / r);
                            return;
                        }
                    }
                } else if (rel.x > width - (data.title_bar_border_radius + 0.5)) {
                    if (rel.y < data.title_bar_border_radius + 0.5) {
                        p = rel - vec2(width - data.title_bar_border_radius, data.title_bar_border_radius);
                        float r = length(p);
                        if (r > data.title_bar_border_radius - 1.0) {
                            out_color = data.title_bar_color * coverage(data.title_bar_border_radius - r, p / r);
                            return;
                        }
                    }
                }
            }
            out_color = data.title_bar_color;
            return;
        }
    } else {
        title_height = 0.0;
        r0 = data.border_radius;
    }
    if (data.border || data.dim) {
        float bw = data.border ? data.border_width : 0.0;
		height = height - title_height;
		rel.y = rel.y - title_height;
        if (data.border_radius > 0.0) {
            float r1 = data.border_radius;
            float radius1 = r1 + bw;
            float radius0 = r0 + bw;

            vec2 p;
            if (rel.y < radius0 + 0.5) {
                if (r0 > 0.0) {
                    if (rel.x < radius0 + 0.5) {
                        p = rel - vec2(radius0, radius0);
                        out_color = circumference(p, r0, bw, data.border_top, data.border_left);
                        return;
                    } else if (rel.x > width - (radius0 + 0.5)) {
                        p = rel - vec2(width - radius0, radius0);
                        out_color = circumference(p, r0, bw, data.border_top, data.border_right);
                        return;
                    }
                }
            } else if (rel.y > height - (radius1 + 0.5)) {
                if (rel.x < radius1 + 0.5) {
                    p = rel - vec2(radius1, height - radius1);
                    out_color = circumference(p, r1, bw, data.border_bottom, data.border_left);
                    return;
                } else if (rel.x > width - (radius1 + 0.5)) {
                    p = rel - vec2(width - radius1, height - radius1);
                    out_color = circumference(p, r1, bw, data.border_bottom, data.border_right);
                    return;
                }
            }
        }

        if (rel.x < bw) {
            out_color = data.border_left;
            return;
        }
        if (rel.x > width - bw) {
            out_color = data.border_right;
            return;
        }
        if (rel.y < bw) {
            out_color = data.border_top;
            return;
        }
        if (rel.y > height - bw) {
            out_color = data.border_bottom;
            return;
        }
    }
	if (data.dim) {
		out_color = data.dim_color;
	} else {
	    discard;
	}
}
