#extension GL_OES_EGL_image_external : require

precision highp float;

varying vec2 v_texcoord;
uniform samplerExternalOES texture0;
uniform float alpha;
uniform vec4 box;
uniform vec4 tex_box;
uniform bool swap_xy;
uniform bool flip_x;
uniform bool flip_y;
uniform float radius_top;
uniform float radius_bottom;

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

void main() {
    vec2 uv = clamp(v_texcoord, tex_box.xy, tex_box.zw);
    vec2 pos = vec2(gl_FragCoord);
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
    if (radius_top > 0.0) {
        if (rel.x < radius_top + 0.5) {
            if (rel.y < radius_top + 0.5) {
                vec2 p = rel - vec2(radius_top);
                float r = length(p);
                if (r > radius_top - 1.0) {
                    float opacity = coverage(radius_top - r, p / r);
                    gl_FragColor = texture2D(texture0, uv) * alpha * opacity;
                    return;
                }
            }
        } else if (rel.x > width - (radius_top + 0.5)) {
            if (rel.y < radius_top + 0.5) {
                vec2 p = rel - vec2(width - radius_top, radius_top);
                float r = length(p);
                if (r > radius_top - 1.0) {
                    float opacity = coverage(radius_top - r, p / r);
                    gl_FragColor = texture2D(texture0, uv) * alpha * opacity;
                    return;
                }
            }
        }
    }
    if (radius_bottom > 0.0) {
        if (rel.x < radius_bottom + 0.5) {
            if (rel.y > height - (radius_bottom + 0.5)) {
                vec2 p = rel - vec2(radius_bottom, height - radius_bottom);
                float r = length(p);
                if (r > radius_bottom - 1.0) {
                    float opacity = coverage(radius_bottom - r, p / r);
                    gl_FragColor = texture2D(texture0, uv) * alpha * opacity;
                    return;
                }
            }
        } else if (rel.x > width - (radius_bottom + 0.5)) {
            if (rel.y > height - (radius_bottom + 0.5)) {
                vec2 p = rel - vec2(width - radius_bottom, height - radius_bottom);
                float r = length(p);
                if (r > radius_bottom - 1.0) {
                    float opacity = coverage(radius_bottom - r, p / r);
                    gl_FragColor = texture2D(texture0, uv) * alpha * opacity;
                    return;
                }
            }
        }
    }
	gl_FragColor = texture2D(texture0, uv) * alpha;
}
