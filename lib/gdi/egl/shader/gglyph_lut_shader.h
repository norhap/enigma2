#pragma once
#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif
#include <lib/gdi/gfont_atlas.h>
#include <stddef.h>

// Draws glyphs from the atlas using the same 16-level coverage table as the
// CPU path in eTextPara::blit: level = (mask >> 4), level 0 is not drawn.
class gGlyphLutShader {
private:
	GLuint m_program_id = 0;
	GLuint m_vbo = 0;
	size_t m_vbo_capacity_bytes = 0;
	unsigned int m_glErrorCount = 0;

	GLint m_projection_location = -1;
	GLint m_texture_location = -1;
	GLint m_lut_location = -1;

	GLuint compileShader(GLenum type, const char* source);
	void bindVAO();
	void unbindVAO();
	bool ensureVboCapacity(size_t bytes);
	GLenum checkError(const char* stage, size_t bytes = 0);

public:
	gGlyphLutShader();
	~gGlyphLutShader();

	bool init();
	// Release before destroying the current context; the destructor cannot issue GL calls.
	void release(bool contextCurrent = true);
	void bind();

	// Scene framebuffer uses rows in the same order as the CPU surface (no Y flip).
	void setFramebufferResolution(float width, float height);
	// lut holds 16 RGBA entries, one per coverage level (index 0 is unused).
	void setLut(const float* lut);
	void drawGlyph(float x, float y, const glyph_uv& uv);
};
