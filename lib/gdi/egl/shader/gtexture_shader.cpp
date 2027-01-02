#include <lib/gdi/egl/shader/gtexture_shader.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/base/eerror.h>
#include <algorithm>

// ---------------------------------------------------------------------------
// GLES 3.0 shader sources
// ---------------------------------------------------------------------------
#if defined(HAVE_GLES3)
static const char *vertex_shader_es3 = R"(#version 300 es
    layout(location = 0) in vec4 pos_uv;
    uniform mat4 u_projection;
    out vec2 v_uv;
    out vec2 v_pos;
    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv  = pos_uv.zw;
        v_pos = pos_uv.xy;
    }
)";

static const char *fragment_shader_es3 = R"(#version 300 es
    precision mediump float;

    in vec2 v_uv;
    in vec2 v_pos;
    out vec4 frag_color;

    uniform sampler2D u_texture;
    uniform sampler2D u_previous_texture;
    uniform float u_transition;
    uniform int u_current_premultiplied;
    uniform int u_previous_premultiplied;
    uniform float u_global_alpha;
    uniform int u_alpha_test;
    uniform int u_luma_texture;
    uniform int u_output_bgra;

    uniform vec4 u_rect_size;
    uniform float u_radius;
    uniform int u_edges;

    float cornerCoverage(float r, vec2 d) {
        if (r <= 0.0)
            return 1.0;
        float dist = length(d) - r;
        return clamp(0.5 - dist, 0.0, 1.0);
    }

    float roundedCoverage(vec2 local) {
        float w = u_rect_size.z;
        float h = u_rect_size.w;
        float r = min(u_radius, min(w, h) * 0.5);
        float c = 1.0;
        if ((u_edges & 1) != 0 && local.x < r && local.y < r)
            c = cornerCoverage(r, vec2(r - local.x, r - local.y));
        else if ((u_edges & 2) != 0 && local.x > w - r && local.y < r)
            c = cornerCoverage(r, vec2(local.x - (w - r), r - local.y));
        else if ((u_edges & 4) != 0 && local.x < r && local.y > h - r)
            c = cornerCoverage(r, vec2(r - local.x, local.y - (h - r)));
        else if ((u_edges & 8) != 0 && local.x > w - r && local.y > h - r)
            c = cornerCoverage(r, vec2(local.x - (w - r), local.y - (h - r)));
        return c;
    }

    void main() {
        float coverage = 1.0;
        if (u_radius > 0.0) {
            coverage = roundedCoverage(v_pos - u_rect_size.xy);
            if (coverage <= 0.0)
                discard;
        }

        vec4 tex_color = texture(u_texture, v_uv);
        if (u_transition < 1.0) {
            vec4 previous = texture(u_previous_texture, v_uv);
            float alpha = mix(previous.a, tex_color.a, u_transition);
            vec3 premultiplied = mix(u_previous_premultiplied == 1 ? previous.rgb : previous.rgb * previous.a, u_current_premultiplied == 1 ? tex_color.rgb : tex_color.rgb * tex_color.a, u_transition);
            tex_color = vec4(alpha > 0.0001 ? premultiplied / alpha : vec3(0.0), alpha);
        }
        else if (u_current_premultiplied == 1 && tex_color.a > 0.0001)
            tex_color.rgb /= tex_color.a;
        if (u_luma_texture == 1)
            tex_color = vec4(tex_color.r, tex_color.r, tex_color.r, tex_color.a);
        if ((u_alpha_test == 1 && tex_color.a < 0.5) || (u_alpha_test == 2 && tex_color.a <= 0.0)) discard;
        frag_color = vec4(u_output_bgra == 1 ? tex_color.bgr : tex_color.rgb, tex_color.a * u_global_alpha * coverage);
    }
)";
#endif

// Copies only pixels fully inside both rounded outlines, leaving the bar's
// antialiased edge untouched.
static const char *clip_fragment_shader_es2 = R"(#version 100
#ifdef GL_FRAGMENT_PRECISION_HIGH
    precision highp float;
#else
    precision mediump float;
#endif
    varying vec2 v_uv;
    varying vec2 v_pos;
    uniform sampler2D u_texture;
    uniform vec4 u_first;
    uniform vec4 u_second;
    uniform vec4 u_radii;
    float outline(vec4 rect) {
        vec2 center = rect.zw * 0.5;
        vec2 p = v_pos - rect.xy - center;
        float r = p.x < 0.0 ? (p.y < 0.0 ? u_radii.x : u_radii.z)
                            : (p.y < 0.0 ? u_radii.y : u_radii.w);
        r = min(r, min(center.x, center.y));
        vec2 d = abs(p) - center + r;
        return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - r;
    }
    void main() {
        if (max(outline(u_first), outline(u_second)) > -0.45)
            discard;
        gl_FragColor = texture2D(u_texture, v_uv);
    }
)";

// Drops the pixels of a selected row that only show its background, so a bar
// drawn elsewhere in the row stays visible between the text and the icons.
static const char *content_fragment_shader_es2 = R"(#version 100
#ifdef GL_FRAGMENT_PRECISION_HIGH
    precision highp float;
#else
    precision mediump float;
#endif
    varying vec2 v_uv;
    varying vec2 v_pos;
    uniform sampler2D u_texture;
    uniform sampler2D u_bar;
    uniform vec4 u_bar_rect;
    uniform vec4 u_base; // alpha 0: nothing known below the pixmap
    uniform int u_alpha_test;
    uniform vec4 u_first;
    uniform vec4 u_second;
    uniform vec4 u_radii;
    uniform sampler2D u_window; // blended over the row
    uniform vec4 u_window_rect; // without a size there is none
    float outline(vec4 rect) {
        vec2 center = rect.zw * 0.5;
        vec2 p = v_pos - rect.xy - center;
        float r = p.x < 0.0 ? (p.y < 0.0 ? u_radii.x : u_radii.z)
                            : (p.y < 0.0 ? u_radii.y : u_radii.w);
        r = min(r, min(center.x, center.y));
        vec2 d = abs(p) - center + r;
        return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - r;
    }
    void main() {
        if (max(outline(u_first), outline(u_second)) > -0.45)
            discard;
        vec4 row = texture2D(u_texture, v_uv);
        vec3 background = u_base.rgb;
        bool known = u_base.a > 0.5;
        vec2 inside = v_pos - u_bar_rect.xy;
        if (inside.x > 0.0 && inside.y > 0.0 && inside.x < u_bar_rect.z && inside.y < u_bar_rect.w) {
            vec4 bar = texture2D(u_bar, inside / u_bar_rect.zw);
            if (u_alpha_test == 0) {
                background = mix(background, bar.rgb, bar.a);
                known = known || bar.a > 0.998;
            } else if (u_alpha_test == 1 ? bar.a >= 0.5 : bar.a > 0.0) {
                background = bar.rgb;
                known = true;
            }
        }
        // Allow for the rounding of each software blend.
        float tolerance = 2.5 / 255.0;
        vec2 behind = v_pos - u_window_rect.xy;
        if (behind.x > 0.0 && behind.y > 0.0 && behind.x < u_window_rect.z && behind.y < u_window_rect.w) {
            vec4 window = texture2D(u_window, behind / u_window_rect.zw);
            background = mix(background, window.rgb, window.a);
            known = known || window.a > 0.998;
            tolerance *= 2.0;
        }
        if (known && all(lessThan(abs(row.rgb - background), vec3(tolerance))))
            discard;
        gl_FragColor = row;
    }
)";

#if defined(HAVE_GLES3)
static const char *clip_fragment_shader_es3 = R"(#version 300 es
    precision highp float;
    in vec2 v_uv;
    in vec2 v_pos;
    uniform sampler2D u_texture;
    uniform vec4 u_first;
    uniform vec4 u_second;
    uniform vec4 u_radii;
    out vec4 frag_color;
    float outline(vec4 rect) {
        vec2 center = rect.zw * 0.5;
        vec2 p = v_pos - rect.xy - center;
        float r = p.x < 0.0 ? (p.y < 0.0 ? u_radii.x : u_radii.z)
                            : (p.y < 0.0 ? u_radii.y : u_radii.w);
        r = min(r, min(center.x, center.y));
        vec2 d = abs(p) - center + r;
        return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - r;
    }
    void main() {
        if (max(outline(u_first), outline(u_second)) > -0.45)
            discard;
        frag_color = texture(u_texture, v_uv);
    }
)";
#endif

// ---------------------------------------------------------------------------
// GLES 2.0 shader sources
// ---------------------------------------------------------------------------
static const char *vertex_shader_es2 = R"(#version 100
    attribute vec4 pos_uv;
    uniform mat4 u_projection;
    varying vec2 v_uv;
    varying vec2 v_pos;
    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv  = pos_uv.zw;
        v_pos = pos_uv.xy;
    }
)";

static const char *fragment_shader_es2 = R"(#version 100
    precision mediump float;

    varying vec2 v_uv;
    varying vec2 v_pos;

    uniform sampler2D u_texture;
    uniform sampler2D u_previous_texture;
    uniform float u_transition;
    uniform int u_current_premultiplied;
    uniform int u_previous_premultiplied;
    uniform float u_global_alpha;
    uniform int u_alpha_test;
    uniform int u_luma_texture;
    uniform int u_output_bgra;

    uniform vec4 u_rect_size;
    uniform float u_radius;
    // Per-corner radii (GLSL ES 1.00 has no bitwise ops on integers)
    uniform float u_r_tl;
    uniform float u_r_tr;
    uniform float u_r_bl;
    uniform float u_r_br;

    float cornerCoverage(float r, vec2 d) {
        if (r <= 0.0)
            return 1.0;
        float dist = length(d) - r;
        return clamp(0.5 - dist, 0.0, 1.0);
    }

    float roundedCoverage(vec2 local) {
        float w = u_rect_size.z;
        float h = u_rect_size.w;
        float max_r = min(w, h) * 0.5;
        float r_tl = min(u_r_tl, max_r);
        float r_tr = min(u_r_tr, max_r);
        float r_bl = min(u_r_bl, max_r);
        float r_br = min(u_r_br, max_r);
        float c = 1.0;
        if (local.x < r_tl && local.y < r_tl)
            c = cornerCoverage(r_tl, vec2(r_tl - local.x, r_tl - local.y));
        else if (local.x > w - r_tr && local.y < r_tr)
            c = cornerCoverage(r_tr, vec2(local.x - (w - r_tr), r_tr - local.y));
        else if (local.x < r_bl && local.y > h - r_bl)
            c = cornerCoverage(r_bl, vec2(r_bl - local.x, local.y - (h - r_bl)));
        else if (local.x > w - r_br && local.y > h - r_br)
            c = cornerCoverage(r_br, vec2(local.x - (w - r_br), local.y - (h - r_br)));
        return c;
    }

    void main() {
        float coverage = 1.0;
        if (u_radius > 0.0) {
            coverage = roundedCoverage(v_pos - u_rect_size.xy);
            if (coverage <= 0.0)
                discard;
        }

        vec4 tex_color = texture2D(u_texture, v_uv);
        if (u_transition < 1.0) {
            vec4 previous = texture2D(u_previous_texture, v_uv);
            float alpha = mix(previous.a, tex_color.a, u_transition);
            vec3 premultiplied = mix(u_previous_premultiplied == 1 ? previous.rgb : previous.rgb * previous.a, u_current_premultiplied == 1 ? tex_color.rgb : tex_color.rgb * tex_color.a, u_transition);
            tex_color = vec4(alpha > 0.0001 ? premultiplied / alpha : vec3(0.0), alpha);
        }
        else if (u_current_premultiplied == 1 && tex_color.a > 0.0001)
            tex_color.rgb /= tex_color.a;
        if (u_luma_texture == 1)
            tex_color = vec4(tex_color.r, tex_color.r, tex_color.r, tex_color.a);
        if ((u_alpha_test == 1 && tex_color.a < 0.5) || (u_alpha_test == 2 && tex_color.a <= 0.0)) discard;
        gl_FragColor = vec4(u_output_bgra == 1 ? tex_color.bgr : tex_color.rgb, tex_color.a * u_global_alpha * coverage);
    }
)";

// ---------------------------------------------------------------------------

gTextureShader::gTextureShader() : m_program_id(0), m_vbo(0)
{
}

gTextureShader::~gTextureShader() = default;

void gTextureShader::release(bool contextCurrent)
{
    if (contextCurrent && m_vbo)
        glDeleteBuffers(1, &m_vbo);
    if (contextCurrent && m_program_id)
        glDeleteProgram(m_program_id);
    if (contextCurrent && m_blend_program)
        glDeleteProgram(m_blend_program);
    if (contextCurrent && m_clip_program)
        glDeleteProgram(m_clip_program);
    if (contextCurrent && m_content_program)
        glDeleteProgram(m_content_program);
    m_vbo = 0;
    m_program_id = 0;
    m_blend_program = 0;
    m_blend_checked = false;
    m_clip_program = 0;
    m_clip_checked = false;
    m_content_program = 0;
    m_content_checked = false;
    m_uniforms.reset();
}

GLuint gTextureShader::compileShader(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    if (!shader) {
        eWarning("[gTextureShader] failed to create shader type=0x%x", type);
        return 0;
    }
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLchar info_log[512] = {};
        glGetShaderInfoLog(shader, 512, nullptr, info_log);
        eWarning("[gTextureShader] compilation failed: %s", info_log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool gTextureShader::init()
{
    if (m_program_id || m_vbo) {
        eWarning("[gTextureShader] shader is already initialized");
        return false;
    }
    gles::ShaderLocale shaderLocale;
    if (!shaderLocale.valid()) {
        eWarning("[gTextureShader] failed to select C numeric locale");
        return false;
    }
#if defined(HAVE_GLES3)
    const char *vs_src = gles::isGLES3() ? vertex_shader_es3   : vertex_shader_es2;
    const char *fs_src = gles::isGLES3() ? fragment_shader_es3 : fragment_shader_es2;
#else
    const char *vs_src = vertex_shader_es2;
    const char *fs_src = fragment_shader_es2;
#endif

    GLuint vertex_shader   = compileShader(GL_VERTEX_SHADER,   vs_src);
    GLuint fragment_shader = compileShader(GL_FRAGMENT_SHADER, fs_src);

    if (!vertex_shader || !fragment_shader) {
        if (vertex_shader) glDeleteShader(vertex_shader);
        if (fragment_shader) glDeleteShader(fragment_shader);
        return false;
    }

    m_program_id = glCreateProgram();
    if (!m_program_id) {
        eWarning("[gTextureShader] failed to create program");
        glDeleteShader(vertex_shader);
        glDeleteShader(fragment_shader);
        return false;
    }
    m_uniforms.reset();

    if (!gles::isGLES3()) {
        glBindAttribLocation(m_program_id, 0, "pos_uv");
    }

    glAttachShader(m_program_id, vertex_shader);
    glAttachShader(m_program_id, fragment_shader);
    glLinkProgram(m_program_id);

    glDeleteShader(vertex_shader);
    glDeleteShader(fragment_shader);

    GLint linked = GL_FALSE;
    glGetProgramiv(m_program_id, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLchar info_log[512] = {};
        glGetProgramInfoLog(m_program_id, sizeof(info_log), nullptr, info_log);
        eWarning("[gTextureShader] program link failed: %s", info_log);
        release();
        return false;
    }

    m_projection_location  = glGetUniformLocation(m_program_id, "u_projection");
    m_texture_location     = glGetUniformLocation(m_program_id, "u_texture");
    m_alpha_location       = glGetUniformLocation(m_program_id, "u_global_alpha");
    m_alpha_test_location  = glGetUniformLocation(m_program_id, "u_alpha_test");
    m_luma_texture_location = glGetUniformLocation(m_program_id, "u_luma_texture");
    m_output_bgra_location = glGetUniformLocation(m_program_id, "u_output_bgra");
    previousTextureLocation = glGetUniformLocation(m_program_id, "u_previous_texture");
    transitionLocation = glGetUniformLocation(m_program_id, "u_transition");
    currentPremultipliedLocation = glGetUniformLocation(m_program_id, "u_current_premultiplied");
    previousPremultipliedLocation = glGetUniformLocation(m_program_id, "u_previous_premultiplied");
    m_rect_size_location   = glGetUniformLocation(m_program_id, "u_rect_size");
    m_radius_location      = glGetUniformLocation(m_program_id, "u_radius");
    m_edges_location       = glGetUniformLocation(m_program_id, "u_edges");

    if (!gles::isGLES3()) {
        m_edges_tl_location = glGetUniformLocation(m_program_id, "u_r_tl");
        m_edges_tr_location = glGetUniformLocation(m_program_id, "u_r_tr");
        m_edges_bl_location = glGetUniformLocation(m_program_id, "u_r_bl");
        m_edges_br_location = glGetUniformLocation(m_program_id, "u_r_br");
    }
    if (m_projection_location < 0 || m_texture_location < 0 || m_alpha_location < 0 ||
        m_alpha_test_location < 0 || m_luma_texture_location < 0 || m_output_bgra_location < 0 ||
        previousTextureLocation < 0 || transitionLocation < 0 || currentPremultipliedLocation < 0 ||
        previousPremultipliedLocation < 0 || m_rect_size_location < 0 || m_radius_location < 0 ||
        (gles::isGLES3() ? m_edges_location < 0 :
            (m_edges_tl_location < 0 || m_edges_tr_location < 0 || m_edges_bl_location < 0 || m_edges_br_location < 0))) {
        eWarning("[gTextureShader] missing shader uniforms");
        release();
        return false;
    }

    glGenBuffers(1, &m_vbo);
    if (!m_vbo) {
        eWarning("[gTextureShader] failed to create vertex buffer");
        release();
        return false;
    }
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    // 6 vertices × 4 floats (x, y, u, v)
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 6 * 4, nullptr, GL_DYNAMIC_DRAW);

    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    glBindBuffer(GL_ARRAY_BUFFER, 0);

    if (!checkError("initialization")) {
        release();
        return false;
    }
    return true;
}

bool gTextureShader::checkError(const char* stage)
{
    const GLenum error = glGetError();
    if (error == GL_NO_ERROR)
        return true;
    eWarning("[gTextureShader] GL error during %s: 0x%x", stage, error);
    return false;
}

bool gTextureShader::supportsExactBlend()
{
    if (m_blend_checked)
        return m_blend_program != 0;
    if (!m_program_id)
        return false;
    m_blend_checked = true;
    GLint range[2] = {}, precision = 0;
    glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, range, &precision);
    if (!checkError("query blend precision") || precision < 23) {
        eWarning("[gTextureShader] exact blend requires fragment highp precision");
        return false;
    }
    gles::ShaderLocale shaderLocale;
    if (!shaderLocale.valid()) {
        eWarning("[gTextureShader] failed to select C numeric locale for blend");
        return false;
    }
    static const char *vertexSource = R"(
        attribute vec4 pos_uv;
        uniform mat4 projection;
        varying highp vec2 uv;
        varying highp vec2 destination_pos;
        void main() {
            gl_Position = projection * vec4(pos_uv.xy, 0.0, 1.0);
            uv = pos_uv.zw;
            destination_pos = pos_uv.xy;
        }
    )";
    static const char *fragmentSource = R"(
        precision highp float;
        varying highp vec2 uv;
        varying highp vec2 destination_pos;
        uniform sampler2D source;
        uniform sampler2D destination;
        uniform vec2 scene_size;
        void main() {
            vec4 s = floor(texture2D(source, uv) * 255.0 + 0.5);
            vec4 d = floor(texture2D(destination, destination_pos / scene_size) * 255.0 + 0.5);
            gl_FragColor = (d + floor((vec4(s.rgb, 255.0) - d) * s.a / 256.0)) / 255.0;
        }
    )";
    const GLuint vertex = compileShader(GL_VERTEX_SHADER, vertexSource);
    const GLuint fragment = compileShader(GL_FRAGMENT_SHADER, fragmentSource);
    if (!vertex || !fragment) {
        if (vertex) glDeleteShader(vertex);
        if (fragment) glDeleteShader(fragment);
        checkError("compile exact blend");
        return false;
    }
    GLuint program = glCreateProgram();
    if (program) {
        glBindAttribLocation(program, 0, "pos_uv");
        glAttachShader(program, vertex);
        glAttachShader(program, fragment);
        glLinkProgram(program);
    }
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    if (program)
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
    const bool noError = checkError("initialize exact blend");
    if (!program || !linked || !noError) {
        eWarning("[gTextureShader] exact blend shader unavailable");
        if (program) glDeleteProgram(program);
        return false;
    }
    m_blend_projection = glGetUniformLocation(program, "projection");
    m_blend_scene_size = glGetUniformLocation(program, "scene_size");
    m_blend_source = glGetUniformLocation(program, "source");
    m_blend_destination = glGetUniformLocation(program, "destination");
    const bool uniformsValid = checkError("query blend uniforms");
    if (!uniformsValid || m_blend_projection < 0 || m_blend_scene_size < 0 ||
        m_blend_source < 0 || m_blend_destination < 0) {
        eWarning("[gTextureShader] exact blend shader is missing uniforms");
        glDeleteProgram(program);
        return false;
    }
    m_blend_program = program;
    return true;
}

bool gTextureShader::drawExactBlend(float x, float y, float width, float height, GLuint texture,
    GLuint destination, int sceneWidth, int sceneHeight)
{
    if (!m_blend_program || !texture || !destination || sceneWidth <= 0 || sceneHeight <= 0)
        return false;
    const float projection[16] = {
        2.0f / sceneWidth, 0, 0, 0, 0, 2.0f / sceneHeight, 0, 0,
        0, 0, -1, 0, -1, -1, 0, 1
    };
    const float vertices[24] = {
        x, y, 0, 0, x, y + height, 0, 1, x + width, y, 1, 0,
        x + width, y, 1, 0, x, y + height, 0, 1, x + width, y + height, 1, 1
    };
    glUseProgram(m_blend_program);
    glUniformMatrix4fv(m_blend_projection, 1, GL_FALSE, projection);
    glUniform2f(m_blend_scene_size, sceneWidth, sceneHeight);
    glUniform1i(m_blend_source, 0);
    glUniform1i(m_blend_destination, 1);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, destination);
    glActiveTexture(GL_TEXTURE0);
    bindVAO();
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
    bool success = checkError("upload blend vertices");
    if (success) {
        glDrawArrays(GL_TRIANGLES, 0, 6);
        success = checkError("draw exact blend");
    }
    unbindVAO();
    return checkError("restore blend vertex state") && success;
}

void gTextureShader::bind()
{
    glUseProgram(m_program_id);
}

void gTextureShader::bindVAO()
{
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
}

void gTextureShader::unbindVAO()
{
    glDisableVertexAttribArray(0);
}

void gTextureShader::setResolution(float width, float height)
{
    bind();
    float ortho[16] = {
        2.0f / width, 0.0f, 0.0f, 0.0f,
        0.0f, -2.0f / height, 0.0f, 0.0f,
        0.0f, 0.0f, -1.0f, 0.0f,
        -1.0f, 1.0f, 0.0f, 1.0f
    };
    std::copy(ortho, ortho + 16, m_projection);
    glUniformMatrix4fv(m_projection_location, 1, GL_FALSE, ortho);
}

void gTextureShader::setFramebufferResolution(float width, float height)
{
    bind();
    float ortho[16] = {
        2.0f / width, 0.0f, 0.0f, 0.0f,
        0.0f, 2.0f / height, 0.0f, 0.0f,
        0.0f, 0.0f, -1.0f, 0.0f,
        -1.0f, -1.0f, 0.0f, 1.0f
    };
    std::copy(ortho, ortho + 16, m_projection);
    glUniformMatrix4fv(m_projection_location, 1, GL_FALSE, ortho);
}

GLuint gTextureShader::linkProgram(const char *vertex, const char *fragment, const char *name)
{
    gles::ShaderLocale shaderLocale;
    if (!shaderLocale.valid()) {
        eWarning("[gTextureShader] failed to select C numeric locale for %s", name);
        return 0;
    }
    const GLuint vs = compileShader(GL_VERTEX_SHADER, vertex);
    const GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragment);
    GLuint program = 0;
    if (vs && fs) {
        program = glCreateProgram();
        if (program) {
            glAttachShader(program, vs);
            glAttachShader(program, fs);
            glBindAttribLocation(program, 0, "pos_uv");
            glLinkProgram(program);
            GLint linked = GL_FALSE;
            glGetProgramiv(program, GL_LINK_STATUS, &linked);
            if (!linked) {
                GLchar info[512] = {};
                glGetProgramInfoLog(program, sizeof(info), nullptr, info);
                eWarning("[gTextureShader] %s link failed: %s", name, info);
                glDeleteProgram(program);
                program = 0;
            }
        }
    }
    if (vs)
        glDeleteShader(vs);
    if (fs)
        glDeleteShader(fs);
    if (!program)
        eWarning("[gTextureShader] %s shader unavailable", name);
    return program;
}

bool gTextureShader::initClipProgram()
{
    if (m_clip_checked)
        return m_clip_program != 0;
    m_clip_checked = true;
#if defined(HAVE_GLES3)
    const GLuint program = gles::isGLES3() ?
        linkProgram(vertex_shader_es3, clip_fragment_shader_es3, "clipped copy") :
        linkProgram(vertex_shader_es2, clip_fragment_shader_es2, "clipped copy");
#else
    const GLuint program = linkProgram(vertex_shader_es2, clip_fragment_shader_es2, "clipped copy");
#endif
    if (!program)
        return false;
    m_clip_projection = glGetUniformLocation(program, "u_projection");
    m_clip_first = glGetUniformLocation(program, "u_first");
    m_clip_second = glGetUniformLocation(program, "u_second");
    m_clip_radii = glGetUniformLocation(program, "u_radii");
    m_clip_texture = glGetUniformLocation(program, "u_texture");
    if (m_clip_projection < 0 || m_clip_first < 0 || m_clip_second < 0 || m_clip_radii < 0 ||
        m_clip_texture < 0 || !checkError("clipped copy initialization")) {
        eWarning("[gTextureShader] clipped copy uniforms unavailable");
        glDeleteProgram(program);
        return false;
    }
    m_clip_program = program;
    return true;
}

bool gTextureShader::initContentProgram()
{
    if (m_content_checked)
        return m_content_program != 0;
    m_content_checked = true;
    // GLSL ES 1.00 also compiles in a GLES3 context.
    const GLuint program = linkProgram(vertex_shader_es2, content_fragment_shader_es2, "content copy");
    if (!program)
        return false;
    m_content_projection = glGetUniformLocation(program, "u_projection");
    m_content_texture = glGetUniformLocation(program, "u_texture");
    m_content_bar = glGetUniformLocation(program, "u_bar");
    m_content_bar_rect = glGetUniformLocation(program, "u_bar_rect");
    m_content_base = glGetUniformLocation(program, "u_base");
    m_content_alpha_test = glGetUniformLocation(program, "u_alpha_test");
    m_content_first = glGetUniformLocation(program, "u_first");
    m_content_second = glGetUniformLocation(program, "u_second");
    m_content_radii = glGetUniformLocation(program, "u_radii");
    m_content_window = glGetUniformLocation(program, "u_window");
    m_content_window_rect = glGetUniformLocation(program, "u_window_rect");
    if (m_content_projection < 0 || m_content_texture < 0 || m_content_bar < 0 || m_content_bar_rect < 0 ||
        m_content_base < 0 || m_content_alpha_test < 0 || m_content_first < 0 || m_content_second < 0 ||
        m_content_radii < 0 || m_content_window < 0 || m_content_window_rect < 0 || !checkError("content copy initialization")) {
        eWarning("[gTextureShader] content copy uniforms unavailable");
        glDeleteProgram(program);
        return false;
    }
    m_content_program = program;
    return true;
}

bool gTextureShader::drawContentCopy(const eRect &dest, GLuint texture, float u0, float v0, float u1, float v1,
    const gRowBackground &background)
{
    if (!initContentProgram())
        return false;
    glUseProgram(m_content_program);
    glUniformMatrix4fv(m_content_projection, 1, GL_FALSE, m_projection);
    glUniform4f(m_content_bar_rect, background.rect.x(), background.rect.y(),
        background.rect.width(), background.rect.height());
    glUniform4f(m_content_base, background.base.r / 255.0f, background.base.g / 255.0f, background.base.b / 255.0f,
        background.filled ? 1.0f : 0.0f);
    glUniform1i(m_content_alpha_test, background.alphaTest);
    glUniform1i(m_content_texture, 0);
    glUniform1i(m_content_bar, 1);
    const gRoundedClip &clip = background.clip;
    glUniform4f(m_content_first, clip.first.x(), clip.first.y(), clip.first.width(), clip.first.height());
    glUniform4f(m_content_second, clip.second.x(), clip.second.y(), clip.second.width(), clip.second.height());
    glUniform4f(m_content_radii, (clip.edges & 1) ? clip.radius : 0.0f, (clip.edges & 2) ? clip.radius : 0.0f,
        (clip.edges & 4) ? clip.radius : 0.0f, (clip.edges & 8) ? clip.radius : 0.0f);
    const eRect &window = background.windowRect;
    glUniform1i(m_content_window, 2);
    glUniform4f(m_content_window_rect, window.x(), window.y(), background.window ? window.width() : 0.0f,
        background.window ? window.height() : 0.0f);
    GLint previousBinding = 0, previousWindow = 0;
    glActiveTexture(GL_TEXTURE2);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousWindow);
    glBindTexture(GL_TEXTURE_2D, background.window);
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousBinding);
    glBindTexture(GL_TEXTURE_2D, background.texture);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    const float x = dest.x(), y = dest.y(), w = dest.width(), h = dest.height();
    const float vertices[24] = {
        x, y, u0, v0, x, y + h, u0, v1, x + w, y, u1, v0,
        x + w, y, u1, v0, x, y + h, u0, v1, x + w, y + h, u1, v1
    };
    bindVAO();
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
    bool success = checkError("upload content copy vertices");
    if (success) {
        glDrawArrays(GL_TRIANGLES, 0, 6);
        success = checkError("draw content copy");
    }
    unbindVAO();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, previousWindow);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, previousBinding);
    glActiveTexture(GL_TEXTURE0);
    return checkError("restore content copy state") && success;
}

bool gTextureShader::drawClippedCopy(const eRect &dest, GLuint texture, float u0, float v0, float u1, float v1,
    const gRoundedClip &clip)
{
    if (!initClipProgram())
        return false;
    glUseProgram(m_clip_program);
    glUniformMatrix4fv(m_clip_projection, 1, GL_FALSE, m_projection);
    glUniform4f(m_clip_first, clip.first.x(), clip.first.y(), clip.first.width(), clip.first.height());
    glUniform4f(m_clip_second, clip.second.x(), clip.second.y(), clip.second.width(), clip.second.height());
    glUniform4f(m_clip_radii, (clip.edges & 1) ? clip.radius : 0.0f, (clip.edges & 2) ? clip.radius : 0.0f,
        (clip.edges & 4) ? clip.radius : 0.0f, (clip.edges & 8) ? clip.radius : 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(m_clip_texture, 0);
    const float x = dest.x(), y = dest.y(), w = dest.width(), h = dest.height();
    const float vertices[24] = {
        x, y, u0, v0, x, y + h, u0, v1, x + w, y, u1, v0,
        x + w, y, u1, v0, x, y + h, u0, v1, x + w, y + h, u1, v1
    };
    bindVAO();
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
    bool success = checkError("upload clipped copy vertices");
    if (success) {
        glDrawArrays(GL_TRIANGLES, 0, 6);
        success = checkError("draw clipped copy");
    }
    unbindVAO();
    return checkError("restore clipped copy vertex state") && success;
}

bool gTextureShader::drawTexture(float x, float y, float width, float height, GLuint texture_id, float global_alpha, float radius, uint8_t edges, float u0, float v0, float u1, float v1, int alpha_test,
								 bool luma_texture, float mask_x, float mask_y, float mask_width, float mask_height, bool output_bgra, GLuint previousTexture, float transition, bool currentPremultiplied, bool previousPremultiplied)
{
    bind();

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_id);
    m_uniforms.uniform1i(m_texture_location, 0);
    m_uniforms.uniform1f(m_alpha_location, global_alpha);
    m_uniforms.uniform1i(m_alpha_test_location, alpha_test);
    m_uniforms.uniform1i(m_luma_texture_location, luma_texture ? 1 : 0);
    m_uniforms.uniform1i(m_output_bgra_location, output_bgra ? 1 : 0);
    GLint previousBinding = 0;
    m_uniforms.uniform1f(transitionLocation, previousTexture ? transition : 1.0f);
    m_uniforms.uniform1i(previousTextureLocation, 1);
    m_uniforms.uniform1i(currentPremultipliedLocation, currentPremultiplied ? 1 : 0);
    m_uniforms.uniform1i(previousPremultipliedLocation, previousPremultiplied ? 1 : 0);
    if (previousTexture) {
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousBinding);
        glBindTexture(GL_TEXTURE_2D, previousTexture);
        glActiveTexture(GL_TEXTURE0);
    }

	if (mask_width <= 0.0f || mask_height <= 0.0f) {
		mask_x = x;
		mask_y = y;
		mask_width = width;
		mask_height = height;
	}

    m_uniforms.uniform4f(m_rect_size_location, mask_x, mask_y, mask_width, mask_height);
    m_uniforms.uniform1f(m_radius_location, radius);

    if (gles::isGLES3()) {
        m_uniforms.uniform1i(m_edges_location, (int)edges);
    } else {
        m_uniforms.uniform1f(m_edges_tl_location, (edges & 1) ? radius : 0.0f);
        m_uniforms.uniform1f(m_edges_tr_location, (edges & 2) ? radius : 0.0f);
        m_uniforms.uniform1f(m_edges_bl_location, (edges & 4) ? radius : 0.0f);
        m_uniforms.uniform1f(m_edges_br_location, (edges & 8) ? radius : 0.0f);
    }

    // x, y, u, v
    float vertices[24] = {
        x,         y,          u0, v0,
        x,         y + height, u0, v1,
        x + width, y,          u1, v0,
        x + width, y,          u1, v0,
        x,         y + height, u0, v1,
        x + width, y + height, u1, v1
    };

    bindVAO();
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
    bool success = checkError("upload vertices");
    if (success) {
        glDrawArrays(GL_TRIANGLES, 0, 6);
        success = checkError("draw texture");
    }
    if (previousTexture) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, previousBinding);
        glActiveTexture(GL_TEXTURE0);
    }
    unbindVAO();
    const bool cleanupSucceeded = checkError("restore texture state");
    return success && cleanupSucceeded;
}
