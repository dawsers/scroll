#version 450

layout(location = 0) out vec4 out_color;
layout(binding = 0) uniform UBO {
	bool enabled;
	float blur;
	float radius_top;
	float radius_bottom;
	bool swap_xy;
	bool flip_x;
	bool flip_y;
	float pad;
	vec4 box;
	vec4 color;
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

// https://gitlab.gnome.org/GNOME/gtk/-/blob/gtk-4-16/gsk/gpu/shaders/gskgpuboxshadow.glsl
#define PI 3.14159265358979323846
#define SQRT1_2 0.70710678118654752440

/* A standard gaussian function, used for weighting samples */
float gauss(float x, float sigma) {
  float sigma_2 = sigma * sigma;
  return 1.0 / sqrt(2.0 * PI * sigma_2) * exp(-(x * x) / (2.0 * sigma_2));
}

/* This approximates the error function, needed for the gaussian integral */
vec2 erf(vec2 x) {
  vec2 s = sign(x), a = abs(x);
  x = 1.0 + (0.278393 + (0.230389 + 0.078108 * (a * a)) * a) * a;
  x *= x;
  return s - s / (x * x);
}

float erf_range(vec2 x, float sigma) {
  vec2 from_to = 0.5 - 0.5 * erf (x / (sigma * SQRT1_2));
  return from_to.y - from_to.x;
}

float ellipse_x(vec2 ellipse, float y) {
  float y_scaled = y / ellipse.y;
  return ellipse.x * sqrt(1.0 - y_scaled * y_scaled);
}

float blur_rect(vec2 rel, vec2 siz, float sigma) {
  return erf_range(vec2(-rel.x, siz.x - rel.x), sigma) * erf_range(vec2(-rel.y, siz.y - rel.y), sigma);
}

float blur_corner(vec2 p, vec2 r, float sigma) {
  if (min (r.x, r.y) <= 0.0)
    return 0.0;

  p /= sigma;
  r /= sigma;

  if (min (p.x, p.y) <= -2.95 ||
      max (p.x - r.x, p.y - r.y) >= 2.95)
    return 0.0;

  float result = 0.0;
  float start = max(p.y - 3.0, 0.0);
  float end = min(p.y + 3.0, r.y);
  float step = (end - start) / 7.0;
  float y = start;
  for (int i = 0; i < 8; i++) {
      float x = r.x - ellipse_x(r, r.y - y);
      result -= gauss(p.y - y, 1.0) * erf_range(vec2 (- p.x, x - p.x), 1.0);
      y += step;
    }
  return step * result;
}

float blur_rounded_rect (vec4 r, vec2 p, float sigma) {
	vec2 rel = p.xy - r.xy;
	vec2 siz = r.zw;
	if (data.flip_x) {
		rel.x = r.z - rel.x;
	}
	if (data.flip_y) {
		rel.y = r.w - rel.y;
	}
	if (data.swap_xy) {
		rel = rel.yx;
		siz = siz.yx;
	}
  float result = blur_rect(rel, siz, sigma);
  result -= blur_corner(rel, vec2(data.radius_top, data.radius_top), sigma);
  result -= blur_corner(vec2(siz.x - rel.x, rel.y), vec2(data.radius_top, data.radius_top), sigma);
  result -= blur_corner(siz - rel, vec2(data.radius_bottom, data.radius_bottom), sigma);
  result -= blur_corner(vec2(rel.x, siz.y - rel.y), vec2(data.radius_bottom, data.radius_bottom), sigma);

  return result;
}

void main() {
	if (!data.enabled) {
		discard;
	}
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
                    float opacity;
					if (data.blur > 0.0) {
						vec4 b = vec4(data.box.x + data.blur, data.box.y + data.blur, data.box.z -
								2.0 * data.blur, data.box.w - 2.0 *	data.blur);
						opacity = blur_rounded_rect(b, pos, data.blur);
					} else {
						opacity = coverage(data.radius_top - r, p / r);
					}
                    out_color = data.color * opacity;
                    return;
                }
            }
        } else if (rel.x > width - (data.radius_top + 0.5)) {
            if (rel.y < data.radius_top + 0.5) {
                vec2 p = rel - vec2(width - data.radius_top, data.radius_top);
                float r = length(p);
                if (r > data.radius_top - 1.0) {
                    float opacity;
					if (data.blur > 0.0) {
						vec4 b = vec4(data.box.x + data.blur, data.box.y + data.blur, data.box.z -
								2.0 * data.blur, data.box.w - 2.0 *	data.blur);
						opacity = blur_rounded_rect(b, pos, data.blur);
					} else {
						opacity = coverage(data.radius_top - r, p / r);
					}
                    out_color = data.color * opacity;
                    return;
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
                    float opacity;
					if (data.blur > 0.0) {
						vec4 b = vec4(data.box.x + data.blur, data.box.y + data.blur, data.box.z -
								2.0 * data.blur, data.box.w - 2.0 *	data.blur);
						opacity = blur_rounded_rect(b, pos, data.blur);
					} else {
						opacity = coverage(data.radius_bottom - r, p / r);
					}
                    out_color = data.color * opacity;
                    return;
                }
            }
        } else if (rel.x > width - (data.radius_bottom + 0.5)) {
            if (rel.y > height - (data.radius_bottom + 0.5)) {
                vec2 p = rel - vec2(width - data.radius_bottom, height - data.radius_bottom);
                float r = length(p);
                if (r > data.radius_bottom - 1.0) {
                    float opacity;
					if (data.blur > 0.0) {
						vec4 b = vec4(data.box.x + data.blur, data.box.y + data.blur, data.box.z -
								2.0 * data.blur, data.box.w - 2.0 *	data.blur);
						opacity = blur_rounded_rect(b, pos, data.blur);
					} else {
						opacity = coverage(data.radius_bottom - r, p / r);
					}
                    out_color = data.color * opacity;
                    return;
                }
            }
        }
    }
	if (data.blur > 0.0) {
		vec4 b = vec4(data.box.x + data.blur, data.box.y + data.blur, data.box.z - 2.0 * data.blur,
				data.box.w - 2.0 * data.blur);
		float opacity = blur_rounded_rect(b, pos, data.blur);
		out_color = data.color * opacity;
	} else {
		out_color = data.color;
	}
}
