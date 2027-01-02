#pragma once

#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif
#include <lib/gdi/gpixmap.h>

// Rounded rectangle filled with an evenly spaced linear gradient (1 to 16 stops).
// Colours use the inverted alpha convention of gPixmap: alpha 0 is opaque.
// The caller controls blending: use SRC_ALPHA / ONE_MINUS_SRC_ALPHA.
class gAdvancedShader {
	GLuint m_program_id = 0;
	GLuint m_vbo = 0;
	GLint m_projection_location = -1;
	GLint m_rect_location = -1;
	GLint m_radii_location = -1;
	GLint m_vertical_location = -1;
	GLint m_count_location = -1;
	GLint m_colors_location = -1;

	GLuint compileShader(GLenum type, const char *source);

public:
	gAdvancedShader() = default;
	~gAdvancedShader() = default;

	bool init();
	// Release before destroying the current context; the destructor cannot issue GL calls.
	void release(bool contextCurrent = true);
	void bind();

	void setResolution(float width, float height);
	// Returns false for invalid input or a GL error. Colours must hold count entries, 1 <= count <= 16.
	bool drawRoundedRect(float x, float y, float width, float height, float radius,
		const gRGB *colors, int count, bool vertical, uint8_t edges = 15);
};
