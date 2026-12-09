#include <lib/gdi/egl/gegl_renderer.h>
#include <lib/base/eerror.h>
#include <lib/gdi/egl/gles_version.h>
#include <cmath>

gEGLRenderer::~gEGLRenderer()
{
	if (m_context != EGL_NO_CONTEXT)
		eWarning("[gEGLRenderer] destroyed without releasing or reporting context loss");
}

bool gEGLRenderer::onOwnerThread(const char *operation) const
{
	if (m_owner != std::this_thread::get_id()) {
		eWarning("[gEGLRenderer] %s called outside the owning thread", operation);
		return false;
	}
	return true;
}

bool gEGLRenderer::currentContext(const char *operation) const
{
	if (m_context == EGL_NO_CONTEXT) {
		eWarning("[gEGLRenderer] %s called without an initialized renderer", operation);
		return false;
	}
	if (!onOwnerThread(operation))
		return false;
	if (eglGetCurrentContext() != m_context) {
		eWarning("[gEGLRenderer] %s called without the owning EGL context current", operation);
		return false;
	}
	return true;
}

bool gEGLRenderer::init(int width, int height)
{
	if (m_context != EGL_NO_CONTEXT || width <= 0 || height <= 0) {
		eWarning("[gEGLRenderer] already initialized or invalid resolution %dx%d", width, height);
		return false;
	}
	const EGLContext context = eglGetCurrentContext();
	const EGLDisplay display = eglGetCurrentDisplay();
	EGLint version = 0;
	if (context == EGL_NO_CONTEXT || display == EGL_NO_DISPLAY ||
		eglQueryContext(display, context, EGL_CONTEXT_CLIENT_VERSION, &version) != EGL_TRUE ||
		version != 2 || gles::version != 2) {
		eWarning("[gEGLRenderer] a current GLES2 context and matching version are required");
		return false;
	}
	if (!m_shader.init())
		return false;
	m_shader.setResolution(width, height);
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] failed to set projection: 0x%x", error);
		m_shader.release();
		return false;
	}
	m_context = context;
	m_owner = std::this_thread::get_id();
	return true;
}

bool gEGLRenderer::drawSurface(const gUnmanagedSurface &surface, float x, float y, float width, float height)
{
	if (!currentContext("draw"))
		return false;
	if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
		width <= 0 || height <= 0) {
		eWarning("[gEGLRenderer] invalid destination rectangle");
		return false;
	}
	const bool cached = gTextureCache::canCache(surface);
	const GLuint texture = cached ? m_cache.getTexture(surface) : uploadSurfaceTexture(surface);
	if (!texture)
		return false;
	const bool luma = surface.bpp == 8 && !surface.clut.data;
	const bool drawn = m_shader.drawTexture(x, y, width, height, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, luma);
	if (!cached) {
		glDeleteTextures(1, &texture);
		const GLenum error = glGetError();
		if (error != GL_NO_ERROR) {
			eWarning("[gEGLRenderer] failed to delete temporary texture: 0x%x", error);
			return false;
		}
	}
	return drawn;
}

bool gEGLRenderer::release()
{
	if (m_context == EGL_NO_CONTEXT)
		return true;
	if (!currentContext("release"))
		return false;
	const bool cacheCleared = m_cache.clear();
	m_shader.release();
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR)
		eWarning("[gEGLRenderer] failed to release shader: 0x%x", error);
	m_context = EGL_NO_CONTEXT;
	m_owner = std::thread::id();
	return cacheCleared && error == GL_NO_ERROR;
}

bool gEGLRenderer::contextLost()
{
	if (m_context == EGL_NO_CONTEXT)
		return true;
	if (!onOwnerThread("contextLost"))
		return false;
	m_cache.contextLost();
	m_shader.release(false);
	m_context = EGL_NO_CONTEXT;
	m_owner = std::thread::id();
	return true;
}
