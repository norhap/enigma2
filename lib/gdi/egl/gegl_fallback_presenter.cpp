#include <lib/gdi/egl/gegl_fallback_presenter.h>
#include <lib/base/eerror.h>

#include <utility>

gEGLFallbackPresenter::~gEGLFallbackPresenter()
{
	if (m_state != State::idle)
		eWarning("[gEGLFallbackPresenter] destroyed without stopping on the owning thread");
}

bool gEGLFallbackPresenter::onOwnerThread(const char *operation) const
{
	if (m_owner == std::this_thread::get_id())
		return true;
	eWarning("[gEGLFallbackPresenter] %s called outside the owning thread", operation);
	return false;
}

bool gEGLFallbackPresenter::startWindow(INativeWindowProvider &provider, int width, int height,
	const gUnmanagedSurface &surface, std::function<bool(const gUnmanagedSurface &)> fallback)
{
	if (m_state != State::idle || width <= 0 || height <= 0 || !fallback) {
		eWarning("[gEGLFallbackPresenter] already active or invalid startup arguments");
		return false;
	}
	if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
		eWarning("[gEGLFallbackPresenter] cannot start while another context is current");
		return false;
	}
	m_owner = std::this_thread::get_id();
	m_provider = &provider;
	m_fallback = std::move(fallback);
	m_state = State::transition;
	if (m_presenter.startWindow(provider, width, height)) {
		m_state = State::egl;
		return true;
	}
	eWarning("[gEGLFallbackPresenter] EGL startup failed; attempting fallback");
	return retryFallback(surface);
}

bool gEGLFallbackPresenter::presentFallback(const gUnmanagedSurface &surface)
{
	if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
		eWarning("[gEGLFallbackPresenter] cannot present fallback while a context is current");
		return false;
	}
	if (!m_provider || !m_provider->allowsFramebufferFallback()) {
		eWarning("[gEGLFallbackPresenter] native provider has not released display ownership");
		return false;
	}
	if (!m_fallback(surface)) {
		eWarning("[gEGLFallbackPresenter] fallback presentation failed");
		return false;
	}
	return true;
}

bool gEGLFallbackPresenter::present(const gUnmanagedSurface &surface, const std::function<bool()> &onEglFailure,
	bool fallbackAfterEglFailure)
{
	return presentImpl(surface, onEglFailure, fallbackAfterEglFailure, false);
}

bool gEGLFallbackPresenter::presentScene(const gUnmanagedSurface &surface, const std::function<bool()> &onEglFailure,
	bool fallbackAfterEglFailure)
{
	return presentImpl(surface, onEglFailure, fallbackAfterEglFailure, true);
}

bool gEGLFallbackPresenter::presentImpl(const gUnmanagedSurface &surface, const std::function<bool()> &onEglFailure,
	bool fallbackAfterEglFailure, bool retainedScene)
{
	if (m_state == State::idle) {
		eWarning("[gEGLFallbackPresenter] cannot present before startup");
		return false;
	}
	if (!onOwnerThread("present"))
		return false;
	if (m_state == State::transition) {
		eWarning("[gEGLFallbackPresenter] handover requires an explicit retry");
		return false;
	}
	if (m_state == State::fallback) {
		if (presentFallback(surface))
			return true;
		m_state = State::transition;
		return false;
	}
	if (retainedScene ? m_presenter.presentScene() : m_presenter.present(surface))
		return true;
	const bool fallbackSafe = !onEglFailure || onEglFailure();
	m_state = State::transition;
	if (!fallbackSafe) {
		eWarning("[gEGLFallbackPresenter] CPU surface is not synchronized; refusing fallback");
		return false;
	}
	if (!fallbackAfterEglFailure) {
		eWarning("[gEGLFallbackPresenter] EGL presentation failed; awaiting stop without fallback");
		return false;
	}
	eWarning("[gEGLFallbackPresenter] EGL presentation failed; attempting fallback");
	return retryFallback(surface);
}

bool gEGLFallbackPresenter::resetScene(const gUnmanagedSurface &surface, bool fullOverwrite)
{
	if (m_state != State::egl || !onOwnerThread("resetScene")) {
		eWarning("[gEGLFallbackPresenter] scene reset requires an active EGL presenter");
		return false;
	}
	return m_presenter.resetScene(surface, fullOverwrite);
}

bool gEGLFallbackPresenter::supportsExactBlend()
{
	return m_state == State::egl && onOwnerThread("supportsExactBlend") && m_presenter.supportsExactBlend();
}

bool gEGLFallbackPresenter::blitScene(const gUnmanagedSurface &source, int x, int y, const gRegion &clip,
	bool alphaTest, gEGLBlendMode blend)
{
	if (m_state != State::egl || !onOwnerThread("blitScene")) {
		eWarning("[gEGLFallbackPresenter] scene blit requires an active EGL presenter");
		return false;
	}
	return m_presenter.blitScene(source, x, y, clip, alphaTest, blend);
}

bool gEGLFallbackPresenter::drawGlyph(const gUnmanagedSurface &glyph, int x, int y, const uint32_t *lut, const gRegion &clip)
{
	if (m_state != State::egl || !onOwnerThread("drawGlyph"))
		return false;
	return m_presenter.drawGlyph(glyph, x, y, lut, clip);
}

bool gEGLFallbackPresenter::readScene(gUnmanagedSurface &surface, const gRegion &clip)
{
	if (m_state != State::egl || !onOwnerThread("readScene")) {
		eWarning("[gEGLFallbackPresenter] scene readback requires an active EGL presenter");
		return false;
	}
	return m_presenter.readScene(surface, clip);
}

bool gEGLFallbackPresenter::updateScene(const gUnmanagedSurface &surface, const gRegion &clip)
{
	if (m_state != State::egl || !onOwnerThread("updateScene")) {
		eWarning("[gEGLFallbackPresenter] scene update requires an active EGL presenter");
		return false;
	}
	return m_presenter.updateScene(surface, clip);
}

bool gEGLFallbackPresenter::fillScene(const gRegion &clip, const gRGB &color)
{
	if (m_state != State::egl || !onOwnerThread("fillScene")) {
		eWarning("[gEGLFallbackPresenter] scene fill requires an active EGL presenter");
		return false;
	}
	return m_presenter.fillScene(clip, color);
}

bool gEGLFallbackPresenter::retryFallback(const gUnmanagedSurface &surface)
{
	if (m_state != State::transition || !onOwnerThread("retryFallback")) {
		eWarning("[gEGLFallbackPresenter] no handover is awaiting retry");
		return false;
	}
	if (!m_presenter.stop()) {
		eWarning("[gEGLFallbackPresenter] EGL cleanup failed; fallback must wait");
		return false;
	}
	if (!presentFallback(surface))
		return false;
	m_state = State::fallback;
	return true;
}

bool gEGLFallbackPresenter::fillSurface(gUnmanagedSurface &surface, const gRegion &clip, const gRGB &color)
{
	if (m_state != State::egl || !onOwnerThread("fillSurface")) {
		eWarning("[gEGLFallbackPresenter] GLES fill requires an active EGL presenter");
		return false;
	}
	return m_presenter.fillSurface(surface, clip, color);
}

bool gEGLFallbackPresenter::captureFrame(const gUnmanagedSurface &surface)
{
	return m_state == State::egl && onOwnerThread("captureFrame") && m_presenter.captureFrame(surface);
}

bool gEGLFallbackPresenter::captureSceneFrame(const gUnmanagedSurface &surface)
{
	return m_state == State::egl && onOwnerThread("captureSceneFrame") && m_presenter.captureSceneFrame(surface);
}

bool gEGLFallbackPresenter::presentFade(const gUnmanagedSurface &surface, std::chrono::milliseconds duration)
{
	return m_state == State::egl && onOwnerThread("presentFade") && m_presenter.presentFade(surface, duration);
}

bool gEGLFallbackPresenter::presentSceneFade(std::chrono::milliseconds duration)
{
	return m_state == State::egl && onOwnerThread("presentSceneFade") && m_presenter.presentSceneFade(duration);
}

bool gEGLFallbackPresenter::discardFrames()
{
	return m_state != State::egl || (onOwnerThread("discardFrames") && m_presenter.discardFrames());
}

bool gEGLFallbackPresenter::captureWindowBefore()
{
	return m_state == State::egl && onOwnerThread("captureWindowBefore") && m_presenter.captureWindowBefore();
}

bool gEGLFallbackPresenter::presentWindowEffect(const eRect &source, bool showing, int animation,
	std::chrono::milliseconds duration)
{
	return m_state == State::egl && onOwnerThread("presentWindowEffect") &&
		m_presenter.presentWindowEffect(source, showing, animation, duration);
}

bool gEGLFallbackPresenter::discardWindowBefore()
{
	return m_state != State::egl || (onOwnerThread("discardWindowBefore") && m_presenter.discardWindowBefore());
}

bool gEGLFallbackPresenter::captureSelectionBefore()
{
	return m_state == State::egl && onOwnerThread("captureSelectionBefore") && m_presenter.captureSelectionBefore();
}

bool gEGLFallbackPresenter::beginSelectionMotion(const gSelectionMotionSpec &spec)
{
	return m_state == State::egl && onOwnerThread("beginSelectionMotion") &&
		m_presenter.beginSelectionMotion(spec);
}

bool gEGLFallbackPresenter::advanceSelectionMotion(unsigned long long nowUs)
{
	return m_state == State::egl && onOwnerThread("advanceSelectionMotion") &&
		m_presenter.advanceSelectionMotion(nowUs);
}

bool gEGLFallbackPresenter::finishSelectionMotion()
{
	return m_state != State::egl || (onOwnerThread("finishSelectionMotion") && m_presenter.finishSelectionMotion());
}

bool gEGLFallbackPresenter::cancelSelectionMotion()
{
	return m_state != State::egl || (onOwnerThread("cancelSelectionMotion") && m_presenter.cancelSelectionMotion());
}

bool gEGLFallbackPresenter::stop()
{
	if (m_state == State::idle)
		return true;
	if (!onOwnerThread("stop"))
		return false;
	m_state = State::transition;
	if (!m_presenter.stop())
		return false;
	m_fallback = {};
	m_provider = nullptr;
	m_owner = std::thread::id();
	m_state = State::idle;
	return true;
}
