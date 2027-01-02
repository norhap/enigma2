#pragma once

#include <lib/gdi/egl/gegl_context.h>
#include <lib/gdi/egl/gegl_renderer.h>
#include <lib/gdi/egl/ganimationeffects.h>
#include <lib/gdi/egl/gselectionmotion.h>
#include <lib/gdi/egl/inative_window_provider.h>
#include <chrono>
#include <string>
#include <thread>

struct gEGLGraphicsInfo
{
	std::string eglVersion;
	std::string glesVersion;
	std::string vendor;
	std::string renderer;
	int surfaceWidth = 0;
	int surfaceHeight = 0;
};

// Experimental presentation, not the Enigma2 main DC. The caller must
// exclusively own the EGL display and serialize access to gles::version.
// Operations must be serialized and performed on the starting render thread.
class gEGLPresenter
{
	gEGLContext m_context;
	gEGLRenderer m_renderer;
	std::thread::id m_owner;
	bool m_active = false;
	bool m_rendererReady = false;
	bool m_versionSet = false;
	int m_previousVersion = 0;
	int m_width = 0;
	int m_height = 0;
	int m_sceneWidth = 0;
	int m_sceneHeight = 0;
	// Retained scene copy taken before a window appears or disappears; 0 when none.
	GLuint m_windowBefore = 0;
	// Copies for the original row, the latest destination and the latest complete scene.
	GLuint m_selectionBefore = 0;
	GLuint m_selectionOrigin = 0;
	GLuint m_selectionTargetBefore = 0;
	GLuint m_selectionAfter = 0;
	gSelectionBarTextures m_selectionTextures;
	gSelectionMotionSpec m_selectionSpec;
	gSelectionMotion m_selectionMotion;
	unsigned long long m_selectionNextUs = 0;
	unsigned long long m_selectionLimitUs = 0;
	INativeWindowProvider *m_provider = nullptr;

	bool onOwnerThread(const char *operation) const;
	bool startRenderer(int width, int height);
	bool preparePresentation(const char *operation);
	bool prepareSceneOperation(const char *operation);
	bool uploadSelectionWindow(const gSelectionWindow &window, const eRect &path, gSelectionBarTextures &textures);
	void releaseSelectionTextures();
	// Runs the fade loop once the transition frames are ready, then discards them.
	bool runFade(bool prepared, std::chrono::milliseconds duration);

public:
	gEGLPresenter() = default;
	~gEGLPresenter();
	gEGLPresenter(const gEGLPresenter &) = delete;
	gEGLPresenter &operator=(const gEGLPresenter &) = delete;

	// If startup cleanup fails, call stop again on the same thread.
	bool startPbuffer(EGLNativeDisplayType display, int width, int height);
	// Provider must outlive the presenter until stop succeeds, including after
	// partial startup or a failed stop.
	bool startWindow(INativeWindowProvider &provider, int width, int height);
	// Query only on the owning render thread while the presenter is active.
	bool getGraphicsInfo(gEGLGraphicsInfo &info);
	// Failed draws are not swapped; the caller can retry or stop.
	bool present(const gUnmanagedSurface &surface);
	// Overwrite the selected pixels on GLES and copy them back before returning.
	// Other scene pixels are not authoritative; the CPU surface remains the source
	// for presentation and may be changed by software between calls.
	bool fillSurface(gUnmanagedSurface &surface, const gRegion &clip, const gRGB &color);
	// Draw into the retained scene only. The CPU surface is stale until readScene.
	// The caller must synchronize CPU reads and writes explicitly and retain its CPU copy if recovery is needed.
	bool fillScene(const gRegion &clip, const gRGB &color);
	bool resetScene(const gUnmanagedSurface &surface, bool fullOverwrite = false);
	bool updateScene(const gUnmanagedSurface &surface, const gRegion &clip);
	bool supportsExactBlend();
	bool blitScene(const gUnmanagedSurface &source, int x, int y, const gRegion &clip,
		bool alphaTest = false, gEGLBlendMode blend = gEGLBlendMode::none);
	// Draw one 8bpp glyph mask through the 16-level LUT into the retained scene.
	bool drawGlyph(const gUnmanagedSurface &glyph, int x, int y, const uint32_t *lut, const gRegion &clip);
	bool readScene(gUnmanagedSurface &surface, const gRegion &clip);
	bool presentScene();
	// Capture the surface currently on screen, then fade from it to another
	// 32-bit surface. presentFade blocks for about the given duration, plus the
	// final swaps, and always discards the capture. It returns true only once
	// the new surface has been presented exactly; otherwise call present().
	bool captureFrame(const gUnmanagedSurface &surface);
	bool captureSceneFrame(const gUnmanagedSurface &surface);
	bool presentFade(const gUnmanagedSurface &surface, std::chrono::milliseconds duration);
	// The same fade, ending on the retained scene instead of a CPU surface.
	// The scene must hold the new frame.
	bool presentSceneFade(std::chrono::milliseconds duration);
	bool discardFrames();
	// Window effect from the retained scene only: captureWindowBefore keeps the scene
	// before the window changed, then presentWindowEffect animates the source rectangle
	// (window position in screen coordinates) and presents the scene. It always consumes
	// the capture. Both require the GPU scene to hold the current frame.
	bool captureWindowBefore();
	bool presentWindowEffect(const eRect &source, bool showing, int animation, std::chrono::milliseconds duration);
	bool discardWindowBefore();
	// A complete retained scene is required at capture and again at begin.
	bool captureSelectionBefore();
	bool beginSelectionMotion(const gSelectionMotionSpec &spec);
	bool advanceSelectionMotion(unsigned long long nowUs);
	bool finishSelectionMotion();
	bool cancelSelectionMotion();
	bool selectionActive() const { return m_selectionNextUs != 0; }
	unsigned long long selectionDeadline() const { return m_selectionNextUs; }
	bool canRetargetSelection(const gSelectionMotionSpec &spec) const;
	bool beginTransition(const gUnmanagedSurface &surface);
	bool presentTransition(float progress);
	bool stop();
};
