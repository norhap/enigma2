#ifndef __lib_gdi_egl_ganimationeffects_h
#define __lib_gdi_egl_ganimationeffects_h

#include <lib/gdi/egl/gegl_renderer.h>
#include <lib/gdi/erect.h>
#include <lib/gdi/gpixmap.h>
#include <vector>

// Look of the moving selection bar: 1 to 16 evenly spaced colours.
struct gSelectionBarStyle {
	std::vector<gRGB> colors;
	bool vertical = true;
	float radius = 0.0f;
};

// Draws the selection bar moving from one rectangle to another onto the screen.
// before and after are retained scene copies (gEGLRenderer::captureSceneCopy) of the
// same width and height. Only the union of from and to is redrawn, so the rest of the
// screen must already show the scene. progress is clamped to [0, 1].
bool composeSelectionBar(gEGLRenderer &renderer, const gSelectionBarStyle &style, GLuint before, GLuint after,
	int width, int height, const eRect &from, const eRect &to, float progress);

#endif
