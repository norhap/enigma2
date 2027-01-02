#include <lib/gdi/egl/gegl_presenter.h>
#include <lib/base/eerror.h>
#include <lib/gdi/egl/ganimationeffects.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/ganimation.h>

gEGLPresenter::~gEGLPresenter()
{
	if (m_active)
		eWarning("[gEGLPresenter] destroyed without stopping on the owning thread");
}

bool gEGLPresenter::onOwnerThread(const char *operation) const
{
	if (m_owner == std::this_thread::get_id())
		return true;
	eWarning("[gEGLPresenter] %s called outside the owning thread", operation);
	return false;
}

bool gEGLPresenter::startPbuffer(EGLNativeDisplayType display, int width, int height)
{
	if (m_active || width <= 0 || height <= 0) {
		eWarning("[gEGLPresenter] already active or invalid dimensions %dx%d", width, height);
		return false;
	}
	m_owner = std::this_thread::get_id();
	m_active = true;
	if (!m_context.initPbuffer(display, width, height)) {
		if (!stop())
			eWarning("[gEGLPresenter] context cleanup requires a retry");
		return false;
	}
	return startRenderer(width, height);
}

bool gEGLPresenter::startWindow(INativeWindowProvider &provider, int width, int height)
{
	if (m_active || width <= 0 || height <= 0) {
		eWarning("[gEGLPresenter] already active or invalid dimensions %dx%d", width, height);
		return false;
	}
	if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
		eWarning("[gEGLPresenter] cannot open a native window while another context is current");
		return false;
	}
	m_owner = std::this_thread::get_id();
	m_active = true;
	m_provider = &provider;
	if (!provider.init(width, height)) {
		eWarning("[gEGLPresenter] native window initialization failed");
		if (!stop())
			eWarning("[gEGLPresenter] native window cleanup requires a retry");
		return false;
	}
	if (!m_context.initWindow(provider.getNativeDisplay(), provider.getNativeWindow(), width, height)) {
		if (!stop())
			eWarning("[gEGLPresenter] native window cleanup requires a retry");
		return false;
	}
	return startRenderer(width, height);
}

bool gEGLPresenter::startRenderer(int width, int height)
{
	m_previousVersion = gles::version;
	gles::version = 2;
	m_versionSet = true;
	if (!m_renderer.init(width, height)) {
		if (!stop())
			eWarning("[gEGLPresenter] renderer cleanup requires a retry");
		return false;
	}
	m_rendererReady = true;
	m_width = width;
	m_height = height;
	return true;
}

bool gEGLPresenter::prepareSceneOperation(const char *operation)
{
	if (!m_active || !m_rendererReady || !onOwnerThread(operation) || !m_context.makeCurrent()) {
		eWarning("[gEGLPresenter] %s requires an active owning context", operation);
		return false;
	}
	return true;
}

bool gEGLPresenter::getGraphicsInfo(gEGLGraphicsInfo &info)
{
	if (!prepareSceneOperation("getGraphicsInfo"))
		return false;
	const EGLDisplay display = eglGetCurrentDisplay();
	const EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
	const char *eglVersion = eglQueryString(display, EGL_VERSION);
	const GLubyte *glesVersion = glGetString(GL_VERSION);
	const GLubyte *vendor = glGetString(GL_VENDOR);
	const GLubyte *renderer = glGetString(GL_RENDERER);
	EGLint width = 0, height = 0;
	if (!eglVersion || !glesVersion || !vendor || !renderer ||
		!eglQuerySurface(display, surface, EGL_WIDTH, &width) ||
		!eglQuerySurface(display, surface, EGL_HEIGHT, &height)) {
		eWarning("[gEGLPresenter] unable to query EGL/GLES graphics information");
		return false;
	}
	info.eglVersion = eglVersion;
	info.glesVersion = reinterpret_cast<const char *>(glesVersion);
	info.vendor = reinterpret_cast<const char *>(vendor);
	info.renderer = reinterpret_cast<const char *>(renderer);
	info.surfaceWidth = width;
	info.surfaceHeight = height;
	return true;
}

bool gEGLPresenter::preparePresentation(const char *operation)
{
	if (!prepareSceneOperation(operation))
		return false;
	glViewport(0, 0, m_width, m_height);
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gEGLPresenter] failed to prepare presentation: 0x%x", error);
		return false;
	}
	return true;
}

bool gEGLPresenter::present(const gUnmanagedSurface &surface)
{
	if (!preparePresentation("present"))
		return false;
	if (!m_renderer.drawSurface(surface, 0, 0, m_width, m_height)) {
		eWarning("[gEGLPresenter] surface drawing failed");
		return false;
	}
	return m_context.swapBuffers();
}

bool gEGLPresenter::resetScene(const gUnmanagedSurface &surface, bool fullOverwrite)
{
	if (!prepareSceneOperation("resetScene"))
		return false;
	m_sceneWidth = m_sceneHeight = 0;
	if (!m_renderer.resetScene(surface, fullOverwrite))
		return false;
	m_sceneWidth = surface.x;
	m_sceneHeight = surface.y;
	return true;
}

bool gEGLPresenter::updateScene(const gUnmanagedSurface &surface, const gRegion &clip)
{
	return prepareSceneOperation("updateScene") && m_renderer.updateScene(surface, clip);
}

bool gEGLPresenter::supportsExactBlend()
{
	return prepareSceneOperation("supportsExactBlend") && m_renderer.supportsExactBlend();
}

bool gEGLPresenter::blitScene(const gUnmanagedSurface &source, int x, int y, const gRegion &clip,
	bool alphaTest, gEGLBlendMode blend)
{
	return prepareSceneOperation("blitScene") && m_renderer.blitScene(source, x, y, clip, alphaTest, blend);
}

bool gEGLPresenter::drawGlyph(const gUnmanagedSurface &glyph, int x, int y, const uint32_t *lut, const gRegion &clip)
{
	return prepareSceneOperation("drawGlyph") && m_renderer.drawGlyph(glyph, x, y, lut, clip);
}

bool gEGLPresenter::readScene(gUnmanagedSurface &surface, const gRegion &clip)
{
	return prepareSceneOperation("readScene") && m_renderer.readScene(surface, clip);
}

bool gEGLPresenter::presentScene()
{
	if (!preparePresentation("presentScene"))
		return false;
	if (!m_renderer.drawScene(0, 0, m_width, m_height)) {
		eWarning("[gEGLPresenter] scene drawing failed");
		return false;
	}
	return m_context.swapBuffers();
}

bool gEGLPresenter::captureFrame(const gUnmanagedSurface &surface)
{
	return prepareSceneOperation("captureFrame") && m_renderer.captureFrame(surface);
}

bool gEGLPresenter::captureSceneFrame(const gUnmanagedSurface &surface)
{
	return prepareSceneOperation("captureSceneFrame") && m_renderer.captureSceneFrame(surface);
}

bool gEGLPresenter::beginTransition(const gUnmanagedSurface &surface)
{
	return m_renderer.hasFrames() && prepareSceneOperation("beginTransition") &&
		m_renderer.prepareTransition(surface);
}

bool gEGLPresenter::presentTransition(float progress)
{
	return preparePresentation("presentTransition") &&
		m_renderer.drawTransition(0, 0, m_width, m_height, progress) && m_context.swapBuffers();
}

bool gEGLPresenter::presentFade(const gUnmanagedSurface &surface, std::chrono::milliseconds duration)
{
	return runFade(beginTransition(surface), duration);
}

bool gEGLPresenter::presentSceneFade(std::chrono::milliseconds duration)
{
	return runFade(m_renderer.hasFrames() && prepareSceneOperation("presentSceneFade") &&
		m_renderer.prepareSceneTransition(), duration);
}

bool gEGLPresenter::runFade(bool success, std::chrono::milliseconds duration)
{
	using Clock = std::chrono::steady_clock;
	using Seconds = std::chrono::duration<float>;
	// Skip the frame that would only repeat the previous image, and do not spin
	// if the driver returns from a swap without waiting for the display.
	constexpr std::chrono::milliseconds frameTime(16);
	constexpr std::chrono::milliseconds minimumFrameTime(10);
	const Clock::time_point start = Clock::now();
	while (success) {
		const Clock::time_point frameStart = Clock::now();
		const float progress = Seconds(frameStart - start + frameTime).count() / Seconds(duration).count();
		if (!(progress < 1.0f))
			break;
		success = presentTransition(progress * progress * (3.0f - 2.0f * progress));
		std::this_thread::sleep_until(frameStart + minimumFrameTime);
	}
	success = success && presentTransition(1.0f);
	return discardFrames() && success;
}

bool gEGLPresenter::discardFrames()
{
	return !m_renderer.hasFrames() ||
		(prepareSceneOperation("discardFrames") && m_renderer.discardFrames());
}

bool gEGLPresenter::captureWindowBefore()
{
	if (!prepareSceneOperation("captureWindowBefore"))
		return false;
	m_renderer.releaseSceneCopy(m_windowBefore);
	const bool captured = m_renderer.captureSceneCopy(m_windowBefore);
	if (!captured)
		m_windowBefore = 0;
	return captured;
}

bool gEGLPresenter::presentWindowEffect(const eRect &source, bool showing, int animation,
	std::chrono::milliseconds duration)
{
	using Clock = std::chrono::steady_clock;
	using Seconds = std::chrono::duration<float>;
	// Same pacing as presentFade.
	constexpr std::chrono::milliseconds frameTime(16);
	constexpr std::chrono::milliseconds minimumFrameTime(10);
	if (!m_windowBefore || !preparePresentation("presentWindowEffect")) {
		discardWindowBefore();
		return false;
	}
	GLuint after = 0;
	bool success = m_renderer.captureSceneCopy(after);
	const eRect full(0, 0, m_width, m_height);
	const Clock::time_point start = Clock::now();
	while (success) {
		const Clock::time_point frameStart = Clock::now();
		const float progress = Seconds(frameStart - start + frameTime).count() / Seconds(duration).count();
		if (!(progress < 1.0f))
			break;
		const float eased = progress * progress * (3.0f - 2.0f * progress);
		// Show: the window grows over the scene without it. Hide: the window shrinks over the scene without it.
		if (showing)
			success = m_renderer.drawRetainedRect(m_windowBefore, m_width, m_height, full, full, 1.0f) &&
				composeWindowEffect(m_renderer, after, m_width, m_height, source, eased, animation);
		else
			success = m_renderer.drawRetainedRect(after, m_width, m_height, full, full, 1.0f) &&
				composeWindowEffect(m_renderer, m_windowBefore, m_width, m_height, source, 1.0f - eased, animation);
		success = success && m_context.swapBuffers();
		std::this_thread::sleep_until(frameStart + minimumFrameTime);
	}
	m_renderer.releaseSceneCopy(after);
	success = success && presentScene();
	discardWindowBefore();
	return success;
}

bool gEGLPresenter::discardWindowBefore()
{
	if (!m_windowBefore)
		return true;
	if (!prepareSceneOperation("discardWindowBefore"))
		return false;
	m_renderer.releaseSceneCopy(m_windowBefore);
	return true;
}

bool gEGLPresenter::captureSelectionBefore()
{
	if (!prepareSceneOperation("captureSelectionBefore"))
		return false;
	m_renderer.releaseSceneCopy(m_selectionBefore);
	const bool captured = m_renderer.captureSceneCopy(m_selectionBefore);
	if (!captured)
		m_selectionBefore = 0;
	return captured;
}

bool gEGLPresenter::canRetargetSelection(const gSelectionMotionSpec &spec) const
{
	return selectionActive() && spec.source && spec.source == m_selectionSpec.source &&
		spec.from == m_selectionSpec.to &&
		spec.bar.pixmap.operator->() == m_selectionSpec.bar.pixmap.operator->() &&
		spec.from.size() == m_selectionSpec.from.size() && spec.to.size() == spec.from.size();
}

// Uploads only the part of the window that the bar can reach along path.
bool gEGLPresenter::uploadSelectionWindow(const gSelectionWindow &window, const eRect &path,
	gSelectionBarTextures &textures)
{
	const eRect area = window.rect & path & eRect(0, 0, m_width, m_height);
	if (!window.picture || area.empty())
		return true;
	const gUnmanagedSurface *surface = window.picture->surface;
	if (!surface || !surface->data || surface->bpp != 32 || window.rect.size() != window.picture->size()) {
		eWarning("[gEGLPresenter] unsupported window in front of the selection");
		return false;
	}
	gUnmanagedSurface part(area.width(), area.height(), 32);
	part.stride = surface->stride;
	part.data = static_cast<uint8_t *>(surface->data) +
		static_cast<size_t>(area.top() - window.rect.top()) * surface->stride +
		static_cast<size_t>(area.left() - window.rect.left()) * 4;
	textures.window = m_renderer.uploadPixmapTexture(part);
	textures.windowRect = area;
	return textures.window != 0;
}

void gEGLPresenter::releaseSelectionTextures()
{
	m_renderer.releaseSceneCopy(m_selectionBefore);
	m_renderer.releaseSceneCopy(m_selectionOrigin);
	m_renderer.releaseSceneCopy(m_selectionTargetBefore);
	m_renderer.releaseSceneCopy(m_selectionAfter);
	m_renderer.releaseSceneCopy(m_selectionTextures.pixmap);
	m_renderer.releaseSceneCopy(m_selectionTextures.gradient);
	m_renderer.releaseSceneCopy(m_selectionTextures.window);
	m_selectionSpec.releasePixmaps();
}

bool gEGLPresenter::beginSelectionMotion(const gSelectionMotionSpec &spec)
{
	if (!m_selectionBefore || (selectionActive() && !canRetargetSelection(spec)) ||
		!prepareSceneOperation("beginSelectionMotion"))
		return false;
	// A retarget keeps the pixmap, so its texture is uploaded once per gesture.
	if (spec.bar.pixmap && !m_selectionTextures.pixmap) {
		if (!spec.bar.pixmap->surface)
			return false;
		m_selectionTextures.pixmap = m_renderer.uploadPixmapTexture(*spec.bar.pixmap->surface);
		if (!m_selectionTextures.pixmap)
			return false;
	}
	eRect path = spec.from | spec.to;
	if (selectionActive())
		path |= m_selectionSpec.from | m_selectionMotion.moving();
	m_renderer.releaseSceneCopy(m_selectionTextures.window);
	if (!uploadSelectionWindow(spec.window, path, m_selectionTextures))
		return false;
	m_renderer.releaseSceneCopy(m_selectionTextures.gradient);
	m_selectionTextures.gradient = uploadSelectionGradient(m_renderer, spec.bar, spec.from.size());
	GLuint after = 0;
	if (!m_renderer.captureSceneCopy(after))
		return false;
	const unsigned long long now = gAnimationNowUs();
	if (selectionActive()) {
		m_renderer.releaseSceneCopy(m_selectionTargetBefore);
		m_selectionTargetBefore = m_selectionBefore;
		m_selectionBefore = 0;
		m_renderer.releaseSceneCopy(m_selectionAfter);
		const eRect origin = m_selectionSpec.from;
		m_selectionSpec = spec;
		m_selectionSpec.from = origin;
		m_selectionMotion.retarget(spec, now);
	} else {
		m_selectionOrigin = m_selectionBefore;
		m_selectionBefore = 0;
		m_selectionSpec = spec;
		m_selectionMotion.start(spec, now);
	}
	m_selectionAfter = after;
	m_selectionLimitUs = now + 1000000ULL;
	m_selectionNextUs = now;
	return advanceSelectionMotion(now);
}

bool gEGLPresenter::advanceSelectionMotion(unsigned long long nowUs)
{
	if (!selectionActive())
		return true;
	if (!preparePresentation("advanceSelectionMotion"))
		return false;
	m_selectionMotion.advance(nowUs);
	if (m_selectionMotion.reached() || nowUs >= m_selectionLimitUs)
		return finishSelectionMotion();
	if (!composeSelectionBar(m_renderer, m_selectionSpec.bar, m_selectionOrigin, m_selectionAfter,
		m_width, m_height, m_selectionSpec.from, m_selectionSpec.to, m_selectionMotion.moving(),
		m_selectionSpec.covered, m_selectionTargetBefore, m_selectionTextures) || !m_context.swapBuffers())
		return false;
	m_selectionNextUs = gAnimationNowUs() +
		static_cast<unsigned long long>(m_selectionMotion.nextFrameDelayMs() * 1000.0f);
	return true;
}

bool gEGLPresenter::finishSelectionMotion()
{
	if (!selectionActive())
		return true;
	const bool presented = presentScene();
	const bool released = cancelSelectionMotion();
	return presented && released;
}

bool gEGLPresenter::cancelSelectionMotion()
{
	m_selectionNextUs = m_selectionLimitUs = 0;
	m_selectionSpec.releasePixmaps();
	if (!m_selectionBefore && !m_selectionOrigin && !m_selectionTargetBefore && !m_selectionAfter &&
		!m_selectionTextures.pixmap && !m_selectionTextures.gradient && !m_selectionTextures.window)
		return true;
	if (!prepareSceneOperation("cancelSelectionMotion"))
		return false;
	releaseSelectionTextures();
	return true;
}

bool gEGLPresenter::fillSurface(gUnmanagedSurface &surface, const gRegion &clip, const gRGB &color)
{
	if (!m_active || !m_rendererReady || !onOwnerThread("fillSurface") || !m_context.makeCurrent()) {
		eWarning("[gEGLPresenter] cannot fill without an active owning context");
		return false;
	}
	if (m_sceneWidth != surface.x || m_sceneHeight != surface.y) {
		if (m_sceneWidth && !m_renderer.destroyScene())
			return false;
		m_sceneWidth = m_sceneHeight = 0;
		if (!m_renderer.createScene(surface))
			return false;
		m_sceneWidth = surface.x;
		m_sceneHeight = surface.y;
	}
	return m_renderer.fillScene(clip, color) && m_renderer.readScene(surface, clip);
}

bool gEGLPresenter::fillScene(const gRegion &clip, const gRGB &color)
{
	return prepareSceneOperation("fillScene") && m_renderer.fillScene(clip, color);
}

bool gEGLPresenter::stop()
{
	if (!m_active)
		return true;
	if (!onOwnerThread("stop"))
		return false;
	bool released = true;
	if (m_rendererReady) {
		if (!m_context.makeCurrent())
			return false;
		m_renderer.releaseSceneCopy(m_windowBefore);
		releaseSelectionTextures();
		m_selectionNextUs = m_selectionLimitUs = 0;
		released = m_renderer.release();
		m_rendererReady = false;
		m_sceneWidth = m_sceneHeight = 0;
	}
	if (m_versionSet) {
		gles::version = m_previousVersion;
		m_versionSet = false;
	}
	if (!m_context.close())
		return false;
	if (m_provider) {
		if (!m_provider->suspend()) {
			eWarning("[gEGLPresenter] native window suspension failed");
			return false;
		}
		m_provider = nullptr;
	}
	m_active = false;
	m_owner = std::thread::id();
	m_width = m_height = 0;
	return released;
}
