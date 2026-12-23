#include <lib/gdi/egl/gegl_context.h>
#include <lib/base/eerror.h>

gEGLContext::~gEGLContext()
{
	if (m_display != EGL_NO_DISPLAY || m_context != EGL_NO_CONTEXT || m_surface != EGL_NO_SURFACE)
		eWarning("[gEGLContext] destroyed without closing EGL resources on the owning thread");
}

bool gEGLContext::onOwnerThread(const char *operation) const
{
	if (m_owner == std::this_thread::get_id())
		return true;
	eWarning("[gEGLContext] %s called outside the owning thread", operation);
	return false;
}

bool gEGLContext::initWindow(EGLNativeDisplayType display, EGLNativeWindowType window, int width, int height)
{
	return init(display, window, width, height, false);
}

bool gEGLContext::initPbuffer(EGLNativeDisplayType display, int width, int height)
{
	return init(display, EGLNativeWindowType(), width, height, true);
}

bool gEGLContext::init(EGLNativeDisplayType nativeDisplay, EGLNativeWindowType window, int width, int height, bool pbuffer)
{
	if (m_display != EGL_NO_DISPLAY) {
		eWarning("[gEGLContext] context is already initialized or requires cleanup");
		return false;
	}
	if (width <= 0 || height <= 0 || eglGetCurrentContext() != EGL_NO_CONTEXT) {
		eWarning("[gEGLContext] invalid dimensions %dx%d or another context is current", width, height);
		return false;
	}
	m_owner = std::this_thread::get_id();
	m_display = eglGetDisplay(nativeDisplay);
	if (m_display == EGL_NO_DISPLAY) {
		eWarning("[gEGLContext] eglGetDisplay failed: 0x%x", eglGetError());
		m_owner = std::thread::id();
		return false;
	}
	if (!eglInitialize(m_display, nullptr, nullptr)) {
		eWarning("[gEGLContext] eglInitialize failed: 0x%x", eglGetError());
		m_display = EGL_NO_DISPLAY;
		m_owner = std::thread::id();
		return false;
	}
	m_displayInitialized = true;
	m_previousApi = eglQueryAPI();
	if (!eglBindAPI(EGL_OPENGL_ES_API)) {
		eWarning("[gEGLContext] eglBindAPI failed: 0x%x", eglGetError());
		close();
		return false;
	}
	m_apiChanged = true;
	const EGLint attributes[] = {
		EGL_SURFACE_TYPE, pbuffer ? EGL_PBUFFER_BIT : EGL_WINDOW_BIT,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
		EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE
	};
	EGLConfig config;
	EGLint count = 0;
	if (!eglChooseConfig(m_display, attributes, &config, 1, &count) || count != 1) {
		eWarning("[gEGLContext] no suitable EGL config: 0x%x", eglGetError());
		close();
		return false;
	}
	const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
	m_context = eglCreateContext(m_display, config, EGL_NO_CONTEXT, contextAttributes);
	if (m_context == EGL_NO_CONTEXT) {
		eWarning("[gEGLContext] eglCreateContext failed: 0x%x", eglGetError());
		close();
		return false;
	}
	const EGLint surfaceAttributes[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_NONE};
	m_surface = pbuffer ? eglCreatePbufferSurface(m_display, config, surfaceAttributes) :
		eglCreateWindowSurface(m_display, config, window, nullptr);
	if (m_surface == EGL_NO_SURFACE) {
		eWarning("[gEGLContext] EGL surface creation failed: 0x%x", eglGetError());
		close();
		return false;
	}
	if (!makeCurrent()) {
		close();
		return false;
	}
	if (!pbuffer) {
		EGLint actualWidth = 0, actualHeight = 0;
		if (eglQuerySurface(m_display, m_surface, EGL_WIDTH, &actualWidth) &&
			eglQuerySurface(m_display, m_surface, EGL_HEIGHT, &actualHeight))
			eDebug("[gEGLContext] EGL window surface %dx%d (requested %dx%d)",
				actualWidth, actualHeight, width, height);
		else
			eWarning("[gEGLContext] cannot query EGL window surface size: 0x%x", eglGetError());
	}
	return true;
}

bool gEGLContext::makeCurrent()
{
	if (!onOwnerThread("makeCurrent") || m_display == EGL_NO_DISPLAY ||
		m_context == EGL_NO_CONTEXT || m_surface == EGL_NO_SURFACE) {
		eWarning("[gEGLContext] cannot make an incomplete context current");
		return false;
	}
	if (eglGetCurrentContext() != EGL_NO_CONTEXT && eglGetCurrentContext() != m_context) {
		eWarning("[gEGLContext] refusing to replace another current context");
		return false;
	}
	if (!eglMakeCurrent(m_display, m_surface, m_surface, m_context)) {
		eWarning("[gEGLContext] eglMakeCurrent failed: 0x%x", eglGetError());
		return false;
	}
	return true;
}

bool gEGLContext::unbind()
{
	if (!onOwnerThread("unbind") || m_display == EGL_NO_DISPLAY) {
		eWarning("[gEGLContext] cannot unbind an uninitialized context");
		return false;
	}
	if (eglGetCurrentContext() != m_context)
		return true;
	if (!eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT)) {
		eWarning("[gEGLContext] unbind failed: 0x%x", eglGetError());
		return false;
	}
	return true;
}

bool gEGLContext::swapBuffers()
{
	if (!onOwnerThread("swapBuffers") || m_display == EGL_NO_DISPLAY ||
		m_surface == EGL_NO_SURFACE || eglGetCurrentContext() != m_context ||
		eglGetCurrentSurface(EGL_DRAW) != m_surface) {
		eWarning("[gEGLContext] cannot swap without the owning context and surface current");
		return false;
	}
	if (!eglSwapBuffers(m_display, m_surface)) {
		eWarning("[gEGLContext] eglSwapBuffers failed: 0x%x", eglGetError());
		return false;
	}
	return true;
}

bool gEGLContext::close()
{
	if (m_display == EGL_NO_DISPLAY)
		return true;
	if (!onOwnerThread("close"))
		return false;
	if (eglGetCurrentContext() != EGL_NO_CONTEXT && eglGetCurrentContext() != m_context) {
		eWarning("[gEGLContext] refusing to close while another context is current");
		return false;
	}
	if (m_context != EGL_NO_CONTEXT && !unbind())
		return false;
	if (m_surface != EGL_NO_SURFACE) {
		if (!eglDestroySurface(m_display, m_surface)) {
			eWarning("[gEGLContext] eglDestroySurface failed: 0x%x", eglGetError());
			return false;
		}
		m_surface = EGL_NO_SURFACE;
	}
	if (m_context != EGL_NO_CONTEXT) {
		if (!eglDestroyContext(m_display, m_context)) {
			eWarning("[gEGLContext] eglDestroyContext failed: 0x%x", eglGetError());
			return false;
		}
		m_context = EGL_NO_CONTEXT;
	}
	if (m_apiChanged) {
		if (!eglBindAPI(m_previousApi)) {
			eWarning("[gEGLContext] restoring the EGL client API failed: 0x%x", eglGetError());
			return false;
		}
		m_apiChanged = false;
	}
	if (m_displayInitialized && !eglTerminate(m_display)) {
		eWarning("[gEGLContext] eglTerminate failed: 0x%x", eglGetError());
		return false;
	}
	m_display = EGL_NO_DISPLAY;
	m_displayInitialized = false;
	m_owner = std::thread::id();
	return true;
}
