#pragma once

#include <lib/gdi/egl/gegl_presenter.h>
#include <functional>
#include <thread>

// Experimental presentation handover, not the main DC or a framebuffer driver.
// All calls must be serialized on the thread that starts the presenter.
class gEGLFallbackPresenter
{
	enum class State { idle, egl, transition, fallback };

	gEGLPresenter m_presenter;
	INativeWindowProvider *m_provider = nullptr;
	std::function<bool(const gUnmanagedSurface &)> m_fallback;
	std::thread::id m_owner;
	State m_state = State::idle;

	bool onOwnerThread(const char *operation) const;
	bool presentFallback(const gUnmanagedSurface &surface);
	bool presentImpl(const gUnmanagedSurface &surface, const std::function<bool()> &onEglFailure,
		bool fallbackAfterEglFailure, bool retainedScene);

public:
	gEGLFallbackPresenter() = default;
	~gEGLFallbackPresenter();
	gEGLFallbackPresenter(const gEGLFallbackPresenter &) = delete;
	gEGLFallbackPresenter &operator=(const gEGLFallbackPresenter &) = delete;

	// Provider and callback captures must outlive a successful stop, including
	// after failed startup or cleanup. Success may mean fallback was selected.
	bool startWindow(INativeWindowProvider &provider, int width, int height,
		const gUnmanagedSurface &surface, std::function<bool(const gUnmanagedSurface &)> fallback);
	bool getGraphicsInfo(gEGLGraphicsInfo &info) {
		return m_state == State::egl && m_presenter.getGraphicsInfo(info);
	}
	// The failure callback returns false when the CPU surface cannot safely be used for fallback.
	bool present(const gUnmanagedSurface &surface, const std::function<bool()> &onEglFailure = {},
		bool fallbackAfterEglFailure = true);
	// The callback must synchronize any pending GPU pixels before allowing fallback.
	bool presentScene(const gUnmanagedSurface &surface, const std::function<bool()> &onEglFailure = {},
		bool fallbackAfterEglFailure = true);
	bool resetScene(const gUnmanagedSurface &surface, bool fullOverwrite = false);
	bool supportsExactBlend();
	bool blitScene(const gUnmanagedSurface &source, int x, int y, const gRegion &clip,
		bool alphaTest = false, gEGLBlendMode blend = gEGLBlendMode::none);
	bool drawGlyph(const gUnmanagedSurface &glyph, int x, int y, const uint32_t *lut, const gRegion &clip);
	bool readScene(gUnmanagedSurface &surface, const gRegion &clip);
	// Copies the region from the CPU surface into the retained scene.
	bool updateScene(const gUnmanagedSurface &surface, const gRegion &clip);
	bool fillScene(const gRegion &clip, const gRGB &color);
	bool fillSurface(gUnmanagedSurface &surface, const gRegion &clip, const gRGB &color);
	// A failed fade does not start a handover; call present() afterwards.
	bool captureFrame(const gUnmanagedSurface &surface);
	bool captureSceneFrame(const gUnmanagedSurface &surface);
	bool presentFade(const gUnmanagedSurface &surface, std::chrono::milliseconds duration);
	bool presentSceneFade(std::chrono::milliseconds duration);
	bool discardFrames();
	bool captureWindowBefore();
	bool presentWindowEffect(const eRect &source, bool showing, int animation, std::chrono::milliseconds duration);
	bool discardWindowBefore();
	bool captureSelectionBefore();
	bool beginSelectionMotion(const gSelectionMotionSpec &spec);
	bool advanceSelectionMotion(unsigned long long nowUs);
	bool finishSelectionMotion();
	bool cancelSelectionMotion();
	bool selectionActive() const { return m_state == State::egl && m_presenter.selectionActive(); }
	unsigned long long selectionDeadline() const {
		return m_state == State::egl ? m_presenter.selectionDeadline() : 0;
	}
	bool canRetargetSelection(const gSelectionMotionSpec &spec) const {
		return m_state == State::egl && m_presenter.canRetargetSelection(spec);
	}
	// After failed handover, retry with a current surface on the owner thread.
	bool retryFallback(const gUnmanagedSurface &surface);
	bool stop();
	bool usingFallback() const { return m_state == State::fallback; }
};
