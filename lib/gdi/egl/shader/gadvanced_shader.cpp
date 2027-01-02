#include <lib/gdi/egl/shader/gadvanced_shader.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/base/eerror.h>
#include <algorithm>
#include <cmath>

// GLES 2.0 only: the renderer requires gles::version == 2.
// Corners use the signed distance to a rounded box. The gradient is a fixed
// loop with constant bounds, which GLSL ES 1.00 fragment shaders require.
static const char *vertex_shader_es2 = R"(#version 100
    attribute vec2 position;
    uniform mat4 u_projection;
    varying vec2 v_pos;

    void main() {
        gl_Position = u_projection * vec4(position, 0.0, 1.0);
        v_pos = position;
    }
)";

static const char *fragment_shader_es2 = R"(#version 100
    #ifdef GL_FRAGMENT_PRECISION_HIGH
    precision highp float;
    #else
    precision mediump float;
    #endif

    varying vec2 v_pos;

    uniform vec4 u_rect;      // x, y, width, height in screen pixels
    uniform vec4 u_radii;     // top left, top right, bottom left, bottom right
    uniform int u_vertical;   // 1: gradient runs top to bottom
    uniform int u_count;      // number of stops
    uniform vec4 u_colors[16];

    float roundedCoverage(vec2 local, vec2 size, float radius) {
        vec2 half_size = size * 0.5;
        vec2 q = abs(local - half_size) - (half_size - vec2(radius));
        float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
        return clamp(0.5 - dist, 0.0, 1.0);
    }

    void main() {
        vec2 local = v_pos - u_rect.xy;
        vec2 half_size = u_rect.zw * 0.5;
        float radius = local.x < half_size.x
            ? (local.y < half_size.y ? u_radii.x : u_radii.z)
            : (local.y < half_size.y ? u_radii.y : u_radii.w);
        float coverage = roundedCoverage(local, u_rect.zw, radius);
        if (coverage <= 0.0)
            discard;

        vec4 color = u_colors[0];
        float axis = (u_vertical == 1) ? local.y : local.x;
        float size = (u_vertical == 1) ? u_rect.w : u_rect.z;
        if (u_count == 2) {
            color = mix(u_colors[0], u_colors[1], floor(axis) / size);
        } else if (u_count == 3) {
            float pixel = floor(axis);
            float halfSize = floor(size * 0.5);
            color = pixel < halfSize
                ? mix(u_colors[0], u_colors[1], pixel * 2.0 / size)
                : mix(u_colors[1], u_colors[2], (pixel - halfSize) * 2.0 / size);
        } else if (u_count > 3) {
            float t = clamp(axis / size, 0.0, 1.0);
            float segments = float(u_count - 1);
            for (int i = 0; i < 15; i++) {
                if (i + 1 >= u_count)
                    break;
                float lo = float(i) / segments;
                float hi = float(i + 1) / segments;
                if (t >= lo && t <= hi)
                    color = mix(u_colors[i], u_colors[i + 1], (t - lo) / (hi - lo));
            }
        }
        gl_FragColor = vec4(color.rgb, color.a * coverage);
    }
)";

GLuint gAdvancedShader::compileShader(GLenum type, const char *source)
{
	GLuint shader = glCreateShader(type);
	if (!shader) {
		eWarning("[gAdvancedShader] failed to create shader type=0x%x", type);
		return 0;
	}
	glShaderSource(shader, 1, &source, nullptr);
	glCompileShader(shader);
	GLint success = GL_FALSE;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
	if (!success) {
		GLchar infoLog[512] = {};
		glGetShaderInfoLog(shader, sizeof(infoLog), nullptr, infoLog);
		eWarning("[gAdvancedShader] shader compilation failed: %s", infoLog);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

bool gAdvancedShader::init()
{
	if (m_program_id || m_vbo) {
		eWarning("[gAdvancedShader] shader is already initialized");
		return false;
	}
	gles::ShaderLocale shaderLocale;
	if (!shaderLocale.valid()) {
		eWarning("[gAdvancedShader] failed to select C numeric locale");
		return false;
	}
	glGetError();
	const GLuint vertexShader = compileShader(GL_VERTEX_SHADER, vertex_shader_es2);
	const GLuint fragmentShader = compileShader(GL_FRAGMENT_SHADER, fragment_shader_es2);
	if (!vertexShader || !fragmentShader) {
		if (vertexShader)
			glDeleteShader(vertexShader);
		if (fragmentShader)
			glDeleteShader(fragmentShader);
		return false;
	}

	m_program_id = glCreateProgram();
	if (!m_program_id) {
		glDeleteShader(vertexShader);
		glDeleteShader(fragmentShader);
		eWarning("[gAdvancedShader] failed to create program");
		return false;
	}
	glBindAttribLocation(m_program_id, 0, "position");
	glAttachShader(m_program_id, vertexShader);
	glAttachShader(m_program_id, fragmentShader);
	glLinkProgram(m_program_id);
	glDeleteShader(vertexShader);
	glDeleteShader(fragmentShader);

	GLint linked = GL_FALSE;
	glGetProgramiv(m_program_id, GL_LINK_STATUS, &linked);
	if (!linked) {
		GLchar infoLog[512] = {};
		glGetProgramInfoLog(m_program_id, sizeof(infoLog), nullptr, infoLog);
		eWarning("[gAdvancedShader] program link failed: %s", infoLog);
		release();
		return false;
	}

	m_projection_location = glGetUniformLocation(m_program_id, "u_projection");
	m_rect_location = glGetUniformLocation(m_program_id, "u_rect");
	m_radii_location = glGetUniformLocation(m_program_id, "u_radii");
	m_vertical_location = glGetUniformLocation(m_program_id, "u_vertical");
	m_count_location = glGetUniformLocation(m_program_id, "u_count");
	m_colors_location = glGetUniformLocation(m_program_id, "u_colors");
	if (m_projection_location < 0 || m_rect_location < 0 || m_radii_location < 0 ||
		m_vertical_location < 0 || m_count_location < 0 || m_colors_location < 0) {
		eWarning("[gAdvancedShader] missing uniforms");
		release();
		return false;
	}

	glGenBuffers(1, &m_vbo);
	if (!m_vbo) {
		release();
		return false;
	}
	glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 12, nullptr, GL_DYNAMIC_DRAW);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gAdvancedShader] init failed: 0x%x", error);
		release();
		return false;
	}
	return true;
}

void gAdvancedShader::release(bool contextCurrent)
{
	if (contextCurrent && m_vbo)
		glDeleteBuffers(1, &m_vbo);
	if (contextCurrent && m_program_id)
		glDeleteProgram(m_program_id);
	m_vbo = 0;
	m_program_id = 0;
}

void gAdvancedShader::bind()
{
	glUseProgram(m_program_id);
}

void gAdvancedShader::setResolution(float width, float height)
{
	bind();
	// Same screen projection as gTextShader: y grows downwards.
	const float ortho[16] = {
		2.0f / width, 0.0f, 0.0f, 0.0f,
		0.0f, -2.0f / height, 0.0f, 0.0f,
		0.0f, 0.0f, -1.0f, 0.0f,
		-1.0f, 1.0f, 0.0f, 1.0f
	};
	glUniformMatrix4fv(m_projection_location, 1, GL_FALSE, ortho);
}

bool gAdvancedShader::drawRoundedRect(float x, float y, float width, float height, float radius,
	const gRGB *colors, int count, bool vertical, uint8_t edges)
{
	if (!m_program_id || !m_vbo || !colors || count < 1 || count > 16 ||
		!std::isfinite(x) || !std::isfinite(y) || !(width > 0.0f) || !(height > 0.0f) ||
		!std::isfinite(radius) || radius < 0.0f) {
		eWarning("[gAdvancedShader] invalid rounded rectangle");
		return false;
	}
	if (count == 3 && colors[1] == colors[2])
		count = 2;
	glGetError();
	float colorValues[16 * 4] = {};
	for (int i = 0; i < count; ++i) {
		colorValues[i * 4 + 0] = colors[i].r / 255.0f;
		colorValues[i * 4 + 1] = colors[i].g / 255.0f;
		colorValues[i * 4 + 2] = colors[i].b / 255.0f;
		colorValues[i * 4 + 3] = (255 - colors[i].a) / 255.0f;
	}
	const float clampedRadius = std::min(radius, std::min(width, height) * 0.5f);
	const float vertices[12] = {
		x, y, x, y + height, x + width, y,
		x + width, y, x, y + height, x + width, y + height
	};

	bind();
	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glUniform4f(m_rect_location, x, y, width, height);
	glUniform4f(m_radii_location, (edges & 1) ? clampedRadius : 0.0f, (edges & 2) ? clampedRadius : 0.0f,
		(edges & 4) ? clampedRadius : 0.0f, (edges & 8) ? clampedRadius : 0.0f);
	glUniform1i(m_vertical_location, vertical ? 1 : 0);
	glUniform1i(m_count_location, count);
	glUniform4fv(m_colors_location, count, colorValues);
	glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
	glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
	glEnableVertexAttribArray(0);
	glDrawArrays(GL_TRIANGLES, 0, 6);
	glDisableVertexAttribArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);

	const GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gAdvancedShader] draw failed: 0x%x", error);
		return false;
	}
	return true;
}
