#include <lib/gdi/egl/shader/gglyph_lut_shader.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/base/eerror.h>
#include <limits>

// ---------------------------------------------------------------------------
// Vertex layout: x, y, u, v (4 floats per vertex, 6 vertices per glyph)
// The fragment shader keeps the CPU coverage rule: level = byte >> 4.
// Loops use constant bounds so GLES2 fragment shaders never index uniforms
// with a dynamic expression.
// ---------------------------------------------------------------------------
#if defined(HAVE_GLES3)
static const char *vertex_shader_es3 = R"(#version 300 es
    layout(location = 0) in vec4 pos_uv;

    uniform mat4 u_projection;

    out vec2 v_uv;

    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv = pos_uv.zw;
    }
)";

static const char *fragment_shader_es3 = R"(#version 300 es
    #ifdef GL_FRAGMENT_PRECISION_HIGH
    precision highp float;
    #else
    precision mediump float;
    #endif

    in vec2 v_uv;

    uniform sampler2D u_texture;
    uniform vec4 u_lut[16];
    out vec4 frag_color;

    void main() {
        float byte_value = floor(texture(u_texture, v_uv).r * 255.0 + 0.5);
        float level = floor(byte_value / 16.0);
        if (level < 0.5)
            discard;
        vec4 color = vec4(0.0);
        for (int i = 1; i < 16; ++i) {
            if (float(i) == level)
                color = u_lut[i];
        }
        frag_color = color;
    }
)";
#endif

static const char *vertex_shader_es2 = R"(#version 100
    attribute vec4 pos_uv;

    uniform mat4 u_projection;

    varying vec2 v_uv;

    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv = pos_uv.zw;
    }
)";

static const char *fragment_shader_es2 = R"(#version 100
    #ifdef GL_FRAGMENT_PRECISION_HIGH
    precision highp float;
    #else
    precision mediump float;
    #endif

    varying vec2 v_uv;

    uniform sampler2D u_texture;
    uniform vec4 u_lut[16];

    void main() {
        // GL_LUMINANCE replicates the single channel into r, g and b
        float byte_value = floor(texture2D(u_texture, v_uv).r * 255.0 + 0.5);
        float level = floor(byte_value / 16.0);
        if (level < 0.5)
            discard;
        vec4 color = vec4(0.0);
        for (int i = 1; i < 16; ++i) {
            if (float(i) == level)
                color = u_lut[i];
        }
        gl_FragColor = color;
    }
)";

// ---------------------------------------------------------------------------

gGlyphLutShader::gGlyphLutShader() = default;

gGlyphLutShader::~gGlyphLutShader() = default;

void gGlyphLutShader::release(bool contextCurrent)
{
	if (contextCurrent && m_vbo)
		glDeleteBuffers(1, &m_vbo);
	if (contextCurrent && m_program_id)
		glDeleteProgram(m_program_id);
	m_vbo = 0;
	m_program_id = 0;
	m_vbo_capacity_bytes = 0;
}

GLuint gGlyphLutShader::compileShader(GLenum type, const char *source)
{
	GLuint shader = glCreateShader(type);
	if (!shader) {
		checkError("create shader");
		eWarning("[gGlyphLutShader] failed to create shader type=0x%x", type);
		return 0;
	}
	glShaderSource(shader, 1, &source, nullptr);
	glCompileShader(shader);

	GLint success = GL_FALSE;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
	if (!success) {
		GLchar info_log[512] = {};
		glGetShaderInfoLog(shader, sizeof(info_log), nullptr, info_log);
		eWarning("[gGlyphLutShader] shader compilation failed: %s", info_log);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

bool gGlyphLutShader::init()
{
	if (m_program_id || m_vbo) {
		eWarning("[gGlyphLutShader] shader is already initialized");
		return false;
	}
	checkError("before glyph LUT shader init");
	gles::ShaderLocale shaderLocale;
	if (!shaderLocale.valid()) {
		eWarning("[gGlyphLutShader] failed to select C numeric locale");
		return false;
	}

#if defined(HAVE_GLES3)
	const char *vs_src = gles::isGLES3() ? vertex_shader_es3 : vertex_shader_es2;
	const char *fs_src = gles::isGLES3() ? fragment_shader_es3 : fragment_shader_es2;
#else
	const char *vs_src = vertex_shader_es2;
	const char *fs_src = fragment_shader_es2;
#endif

	GLuint vertex_shader = compileShader(GL_VERTEX_SHADER, vs_src);
	GLuint fragment_shader = compileShader(GL_FRAGMENT_SHADER, fs_src);
	if (!vertex_shader || !fragment_shader) {
		if (vertex_shader) glDeleteShader(vertex_shader);
		if (fragment_shader) glDeleteShader(fragment_shader);
		return false;
	}

	m_program_id = glCreateProgram();
	if (!m_program_id) {
		checkError("create program");
		eWarning("[gGlyphLutShader] failed to create program");
		glDeleteShader(vertex_shader);
		glDeleteShader(fragment_shader);
		return false;
	}

	if (!gles::isGLES3())
		glBindAttribLocation(m_program_id, 0, "pos_uv");

	glAttachShader(m_program_id, vertex_shader);
	glAttachShader(m_program_id, fragment_shader);
	glLinkProgram(m_program_id);

	glDeleteShader(vertex_shader);
	glDeleteShader(fragment_shader);

	GLint linked = GL_FALSE;
	glGetProgramiv(m_program_id, GL_LINK_STATUS, &linked);
	const GLenum linkError = checkError("link program");
	if (!linked || linkError != GL_NO_ERROR) {
		GLchar infoLog[512] = {};
		glGetProgramInfoLog(m_program_id, sizeof(infoLog), nullptr, infoLog);
		eWarning("[gGlyphLutShader] program link failed: %s", infoLog);
		release();
		return false;
	}

	m_projection_location = glGetUniformLocation(m_program_id, "u_projection");
	m_texture_location = glGetUniformLocation(m_program_id, "u_texture");
	m_lut_location = glGetUniformLocation(m_program_id, "u_lut");
	if (m_projection_location < 0 || m_texture_location < 0 || m_lut_location < 0) {
		eWarning("[gGlyphLutShader] missing uniforms projection=%d texture=%d lut=%d",
			m_projection_location, m_texture_location, m_lut_location);
		release();
		return false;
	}

	glGenBuffers(1, &m_vbo);
	if (!m_vbo) {
		checkError("create buffer");
		eWarning("[gGlyphLutShader] failed to create buffer");
		release();
		return false;
	}
	glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
	if (!ensureVboCapacity(sizeof(float) * 6 * 4 * 64)) {
		release();
		return false;
	}
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	if (checkError("initialise glyph LUT attributes") != GL_NO_ERROR) {
		release();
		return false;
	}
	return true;
}

void gGlyphLutShader::bind()
{
	glUseProgram(m_program_id);
}

void gGlyphLutShader::bindVAO()
{
	const size_t floats_per_vertex = 4;
	glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, floats_per_vertex * sizeof(float), (void*)0);
	glEnableVertexAttribArray(0);
}

void gGlyphLutShader::unbindVAO()
{
	glDisableVertexAttribArray(0);
}

GLenum gGlyphLutShader::checkError(const char *stage, size_t bytes)
{
	GLenum error = glGetError();
	if (error == GL_NO_ERROR)
		return error;
	++m_glErrorCount;
	if (m_glErrorCount <= 8 || m_glErrorCount % 64 == 0)
		eWarning("[gGlyphLutShader] GL error stage=%s error=0x%x count=%u program=%u vbo=%u capacity=%zu requested=%zu",
			stage, error, m_glErrorCount, m_program_id, m_vbo, m_vbo_capacity_bytes, bytes);
	// Do not attribute other pending flags from this operation to the next one.
	for (int i = 0; i < 8 && glGetError() != GL_NO_ERROR; ++i) {}
	return error;
}

bool gGlyphLutShader::ensureVboCapacity(size_t bytes)
{
	if (bytes <= m_vbo_capacity_bytes)
		return true;

	size_t new_capacity = m_vbo_capacity_bytes ? m_vbo_capacity_bytes : sizeof(float) * 6 * 4;
	const size_t max_capacity = static_cast<size_t>(std::numeric_limits<GLsizeiptr>::max());
	while (new_capacity < bytes) {
		if (new_capacity > max_capacity / 2) {
			new_capacity = bytes;
			break;
		}
		new_capacity *= 2;
	}

	glBufferData(GL_ARRAY_BUFFER, new_capacity, nullptr, GL_DYNAMIC_DRAW);
	if (checkError("allocate glyph LUT VBO", new_capacity) != GL_NO_ERROR)
		return false;
	m_vbo_capacity_bytes = new_capacity;
	return true;
}

void gGlyphLutShader::setFramebufferResolution(float width, float height)
{
	checkError("before glyph LUT projection");
	bind();
	float ortho[16] = {
		2.0f / width,  0.0f,           0.0f,  0.0f,
		0.0f,          2.0f / height,  0.0f,  0.0f,
		0.0f,          0.0f,          -1.0f,  0.0f,
		-1.0f,         1.0f,           0.0f,  1.0f
	};
	glUniformMatrix4fv(m_projection_location, 1, GL_FALSE, ortho);
	checkError("set glyph LUT projection");
}

void gGlyphLutShader::setLut(const float *lut)
{
	bind();
	glUniform4fv(m_lut_location, 16, lut);
	checkError("set glyph LUT");
}

void gGlyphLutShader::drawGlyph(float x, float y, const glyph_uv &uv)
{
	const float w = (float)uv.width;
	const float h = (float)uv.height;

	// 6 vertices x 4 floats: x, y, u, v
	const float vertices[24] = {
		x,     y,     uv.u0, uv.v0,
		x,     y + h, uv.u0, uv.v1,
		x + w, y,     uv.u1, uv.v0,
		x + w, y,     uv.u1, uv.v0,
		x,     y + h, uv.u0, uv.v1,
		x + w, y + h, uv.u1, uv.v1
	};

	bind();
	glUniform1i(m_texture_location, 0);
	bindVAO();
	const size_t bytes = sizeof(vertices);
	if (ensureVboCapacity(bytes)) {
		glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, vertices);
		if (checkError("upload glyph LUT VBO", bytes) == GL_NO_ERROR)
			glDrawArrays(GL_TRIANGLES, 0, 6);
	}
	unbindVAO();
	checkError("draw glyph LUT", bytes);
}
