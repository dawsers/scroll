precision highp float;

uniform bool border;
uniform bool title_bar;
uniform bool dim;
uniform float border_width;
uniform float border_radius;
uniform float title_bar_height;
uniform float title_bar_border_radius;
uniform bool swap_xy;
uniform bool flip_x;
uniform bool flip_y;
uniform vec4 box;
uniform vec4 border_top;
uniform vec4 border_bottom;
uniform vec4 border_left;
uniform vec4 border_right;
uniform vec4 title_bar_color;
uniform vec4 dim_color;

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
	if (dim) {
		color += dim_color * inner;
	}
	return color;
}

void main() {
    vec2 pos = vec2(gl_FragCoord);
    float title_height;
    float r0, r1;
    vec2 rel = pos.xy - box.xy;
	float width, height;
	if (flip_x) {
		rel.x = box.z - rel.x;
	}
	if (flip_y) {
		rel.y = box.w - rel.y;
	}
	if (swap_xy) {
		rel = rel.yx;
		width = box.w;
		height = box.z;
	} else {
		width = box.z;
		height = box.w;
	}
    if (title_bar) {
        title_height = floor(title_bar_height + 0.5);
        r0 = 0.0;
        if (rel.y < title_height) {
            // Here, account for radius
            if (title_bar_border_radius > 0.0) {
                vec2 p;
                if (rel.x < title_bar_border_radius + 0.5) {
                    if (rel.y < title_bar_border_radius + 0.5) {
                        p = rel - vec2(title_bar_border_radius);
                        float r = length(p);
                        if (r > title_bar_border_radius - 1.0) {
                            gl_FragColor = title_bar_color * coverage(title_bar_border_radius - r, p / r);
                            return;
                        }
                    }
                } else if (rel.x > width - (title_bar_border_radius + 0.5)) {
                    if (rel.y < title_bar_border_radius + 0.5) {
                        p = rel - vec2(width - title_bar_border_radius, title_bar_border_radius);
                        float r = length(p);
                        if (r > title_bar_border_radius - 1.0) {
                            gl_FragColor = title_bar_color * coverage(title_bar_border_radius - r, p / r);
                            return;
                        }
                    }
                }
            }
            gl_FragColor = title_bar_color;
            return;
        }
    } else {
        title_height = 0.0;
        r0 = border_radius;
    }
    if (border || dim) {
        float bw = border ? border_width : 0.0;
		height = height - title_height;
		rel.y = rel.y - title_height;
        if (border_radius > 0.0) {
            float r1 = border_radius;
            float radius1 = r1 + bw;
            float radius0 = r0 + bw;

            vec2 p;
            if (rel.y < radius0 + 0.5) {
                if (r0 > 0.0) {
                    if (rel.x < radius0 + 0.5) {
                        p = rel - vec2(radius0, radius0);
                        gl_FragColor = circumference(p, r0, bw, border_top, border_left);
                        return;
                    } else if (rel.x > width - (radius0 + 0.5)) {
                        p = rel - vec2(width - radius0, radius0);
                        gl_FragColor = circumference(p, r0, bw, border_top, border_right);
                        return;
                    }
                }
            } else if (rel.y > height - (radius1 + 0.5)) {
                if (rel.x < radius1 + 0.5) {
                    p = rel - vec2(radius1, height - radius1);
                    gl_FragColor = circumference(p, r1, bw, border_bottom, border_left);
                    return;
                } else if (rel.x > width - (radius1 + 0.5)) {
                    p = rel - vec2(width - radius1, height - radius1);
                    gl_FragColor = circumference(p, r1, bw, border_bottom, border_right);
                    return;
                }
            }
        }

        // The straight sides cover whole pixels
        if (rel.x < bw) {
            gl_FragColor = border_left;
            return;
        }
        if (rel.x > width - bw) {
            gl_FragColor = border_right;
            return;
        }
        if (rel.y < bw) {
            gl_FragColor = border_top;
            return;
        }
        if (rel.y > height - bw) {
            gl_FragColor = border_bottom;
            return;
        }
    }
	if (dim) {
		gl_FragColor = dim_color;
	} else {
	    discard;
	}
}
