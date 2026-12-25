#pragma once

#include <EGL/egl.h>
#include <thread>

// Experimental GLES2 context. The caller must exclusively own the EGL display
// and perform all operations, including close(), on the initializing thread.
class gEGLContext
{
	EGLDisplay m_display = EGL_NO_DISPLAY;
	EGLContext m_context = EGL_NO_CONTEXT;
	EGLSurface m_surface = EGL_NO_SURFACE;
	bool m_displayInitialized = false;
	EGLenum m_previousApi = EGL_OPENGL_ES_API;
	bool m_apiChanged = false;
	std::thread::id m_owner;

	bool init(EGLNativeDisplayType display, EGLNativeWindowType window, int width, int height, bool pbuffer);
	bool onOwnerThread(const char *operation) const;

public:
	gEGLContext() = default;
	~gEGLContext();
	gEGLContext(const gEGLContext &) = delete;
	gEGLContext &operator=(const gEGLContext &) = delete;

	bool initWindow(EGLNativeDisplayType display, EGLNativeWindowType window, int width, int height);
	bool initPbuffer(EGLNativeDisplayType display, int width, int height);
	bool makeCurrent();
	bool unbind();
	bool swapBuffers();
	bool close();
};
