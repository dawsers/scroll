#version 450

void main() {
	vec2 pos = vec2(float((gl_VertexIndex + 1) & 2) * 0.5f,
		float(gl_VertexIndex & 2) * 0.5f);
	gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
