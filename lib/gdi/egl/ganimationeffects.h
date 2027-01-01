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

// Destination rectangle and alpha of a window animation preset at a progress in [0, 1].
// Follows the geometry of the OpenATV window effect. Compact presets use the same
// geometry with captureCompactWindow.
struct gWindowEffectRect {
	eRect dest;
	float alpha = 0.0f;
};

// Returns false for an invalid preset, an empty source, or a striped preset, which needs
// its own path. screen_w and screen_h are the size of the screen the window is drawn on.
bool windowEffectRect(const eRect &source, float progress, int screen_w, int screen_h, int animation,
	gWindowEffectRect &out);

// Draws a window, given as its rectangle inside a retained scene copy (texture of width
// and height), to the screen with the preset's geometry and alpha. The screen must
// already show the scene below the window.
bool composeWindowEffect(gEGLRenderer &renderer, GLuint texture, int width, int height, const eRect &source,
	float progress, int animation);

// Compact window effect: only the window rectangle is copied from the scene, on the GPU,
// instead of the whole scene. Valid for compact presets (windowAnimationIsCompact) only.
// Returns false for any other preset, or when the source is not inside the scene.
bool captureCompactWindow(gEGLRenderer &renderer, const eRect &source, int animation, GLuint &texture);

// Draws a window captured by captureCompactWindow with the preset's geometry and alpha.
// source is the window rectangle in screen coordinates; screen_w and screen_h are the
// size of the screen. The screen must already show the scene below the window.
bool composeCompactWindowEffect(gEGLRenderer &renderer, GLuint texture, const eRect &source, float progress,
	int screen_w, int screen_h, int animation);

#endif
