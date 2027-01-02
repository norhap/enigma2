#pragma once

#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif
#include <cstdint>
#include <lib/gdi/erect.h>
#include <lib/gdi/gpixmap.h>
#include <lib/gdi/egl/shader/guniform_cache.h>

struct gRoundedClip {
	eRect first;
	eRect second;
	float radius;
	uint8_t edges;
};

// How a selected row was painted below its content: a pixmap at rect, over base when filled.
struct gRowBackground {
	GLuint texture;
	eRect rect;
	int alphaTest; // gTextureShader mode; alphaTestOff blends the pixmap
	bool filled;
	gRGB base;
	gRoundedClip clip; // only pixels fully inside both outlines are copied
	GLuint window; // translucent window blended over the row, or 0
	eRect windowRect;
};

class gTextureShader {
public:
	/*
	 * Alpha test modes, matching gPixmap::blit with blitAlphaTest:
	 * unscaled 32-bit sources skip only texels with alpha 0, scaled sources
	 * and 8-bit palette sources skip texels with alpha below 128.
	 */
	enum {
		alphaTestOff = 0,
		alphaTestThreshold128 = 1,
		alphaTestNonZero = 2
	};

	static int alphaTestMode(bool alphaTest, bool scaled, bool palette)
	{
		if (!alphaTest)
			return alphaTestOff;
		return (scaled || palette) ? alphaTestThreshold128 : alphaTestNonZero;
	}

private:
	GLuint m_program_id;
	GLuint m_vbo;
	GLuint m_blend_program = 0;
	bool m_blend_checked = false;
	GLint m_blend_projection = -1;
	GLint m_blend_scene_size = -1;
	GLint m_blend_source = -1;
	GLint m_blend_destination = -1;
	GLuint m_clip_program = 0;
	bool m_clip_checked = false;
	GLint m_clip_projection = -1;
	GLint m_clip_first = -1;
	GLint m_clip_second = -1;
	GLint m_clip_radii = -1;
	GLint m_clip_texture = -1;
	GLuint m_content_program = 0;
	bool m_content_checked = false;
	GLint m_content_projection = -1;
	GLint m_content_texture = -1;
	GLint m_content_bar = -1;
	GLint m_content_bar_rect = -1;
	GLint m_content_base = -1;
	GLint m_content_alpha_test = -1;
	GLint m_content_first = -1;
	GLint m_content_second = -1;
	GLint m_content_radii = -1;
	GLint m_content_window = -1;
	GLint m_content_window_rect = -1;
	float m_projection[16] = {};

	GLint m_projection_location;
	GLint m_texture_location;
	GLint m_alpha_location;
	GLint m_alpha_test_location;
	GLint m_luma_texture_location;
	GLint m_output_bgra_location;
	GLint previousTextureLocation, transitionLocation;
	GLint currentPremultipliedLocation, previousPremultipliedLocation;

	GLint m_rect_size_location;
	GLint m_radius_location;
	GLint m_edges_location;

	// ES2-only per-corner radius uniforms (replaces integer bitmask u_edges)
	GLint m_edges_tl_location;
	GLint m_edges_tr_location;
	GLint m_edges_bl_location;
	GLint m_edges_br_location;

	gUniformCache m_uniforms;

	GLuint compileShader(GLenum type, const char* source);
	GLuint linkProgram(const char *vertex, const char *fragment, const char *name);
	bool initClipProgram();
	bool initContentProgram();
	bool checkError(const char* stage);
	void bindVAO();
	void unbindVAO();

public:
	gTextureShader();
	~gTextureShader();
	gTextureShader(const gTextureShader&) = delete;
	gTextureShader& operator=(const gTextureShader&) = delete;

	bool init();
	// Release before destroying the current context; the destructor cannot issue GL calls.
	void release(bool contextCurrent = true);
	void bind();

	bool isInitialized() const { return m_program_id != 0; }
	bool supportsExactBlend();
	bool drawExactBlend(float x, float y, float width, float height, GLuint texture,
		GLuint destination, int sceneWidth, int sceneHeight);
	void setResolution(float width, float height);
	void setFramebufferResolution(float width, float height);
	bool drawClippedCopy(const eRect &dest, GLuint texture, float u0, float v0, float u1, float v1,
		const gRoundedClip &clip);
	// Copies only the pixels that differ from the row's background: text and icons.
	// Pixels whose background is unknown are copied too. Needs blending disabled.
	bool drawContentCopy(const eRect &dest, GLuint texture, float u0, float v0, float u1, float v1,
		const gRowBackground &background);
	bool drawTexture(float x, float y, float width, float height, GLuint texture_id, float global_alpha = 1.0f, float radius = 0.0f, uint8_t edges = 0, float u0 = 0.0f, float v0 = 0.0f,
					 float u1 = 1.0f, float v1 = 1.0f, int alpha_test = alphaTestOff, bool luma_texture = false, float mask_x = 0.0f, float mask_y = 0.0f, float mask_width = -1.0f,
					 float mask_height = -1.0f, bool output_bgra = false, GLuint previousTexture = 0, float transition = 1.0f, bool currentPremultiplied = false, bool previousPremultiplied = false);
};
