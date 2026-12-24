#include <lib/gdi/egl/gegl_presenter.h>
#include <lib/base/eerror.h>
#include <lib/gdi/egl/gles_version.h>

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

bool gEGLPresenter::resetScene(const gUnmanagedSurface &surface)
{
	if (!prepareSceneOperation("resetScene"))
		return false;
	if (m_sceneWidth && !m_renderer.destroyScene()) {
		m_sceneWidth = m_sceneHeight = 0;
		return false;
	}
	m_sceneWidth = m_sceneHeight = 0;
	if (!m_renderer.createScene(surface))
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
	bool alphaTest, bool alphaBlend)
{
	return prepareSceneOperation("blitScene") && m_renderer.blitScene(source, x, y, clip, alphaTest, alphaBlend);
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
