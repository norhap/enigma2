#include <lib/gdi/egl/gegl_context.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/egl/shader/gshader.h>

#include <cassert>
#include <cstdint>
#include <thread>

#ifdef NDEBUG
#error "EGL context tests require assertions"
#endif

void testEglContext()
{
	const EGLenum previousApi = eglQueryAPI();
	assert(eglBindAPI(EGL_OPENGL_API) == EGL_TRUE);
	gEGLContext context;
	assert(!context.initPbuffer(EGL_DEFAULT_DISPLAY, 0, 16));
	assert(!context.makeCurrent());
	assert(!context.swapBuffers());
	assert(context.initPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
	assert(eglGetCurrentContext() != EGL_NO_CONTEXT);
	assert(!context.initPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));

	gEGLContext other;
	assert(!other.initPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
	bool madeCurrent = true;
	bool closed = true;
	std::thread foreign([&]() {
		madeCurrent = context.makeCurrent();
		closed = context.close();
	});
	foreign.join();
	assert(!madeCurrent && !closed);

	gles::version = 2;
	gShader shader;
	assert(shader.init());
	shader.setResolution(16, 16);
	glViewport(0, 0, 16, 16);
	glDisable(GL_BLEND);
	glClearColor(0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawRect(1, 1, 2, 2, 1, 0, 0, 1);
	uint8_t pixel[4] = {};
	glReadPixels(1, 14, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == 255);
	assert(context.swapBuffers());
	assert(context.unbind());
	assert(eglGetCurrentContext() == EGL_NO_CONTEXT);
	assert(!context.swapBuffers());

	EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	const EGLint configAttributes[] = {
		EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE
	};
	EGLConfig config;
	EGLint count = 0;
	assert(eglChooseConfig(display, configAttributes, &config, 1, &count) == EGL_TRUE && count == 1);
	const EGLint surfaceAttributes[] = {EGL_WIDTH, 4, EGL_HEIGHT, 4, EGL_NONE};
	const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
	EGLSurface foreignSurface = eglCreatePbufferSurface(display, config, surfaceAttributes);
	EGLContext foreignContext = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
	assert(foreignSurface != EGL_NO_SURFACE && foreignContext != EGL_NO_CONTEXT);
	assert(eglMakeCurrent(display, foreignSurface, foreignSurface, foreignContext) == EGL_TRUE);
	assert(!context.makeCurrent() && !context.close());
	assert(eglGetCurrentContext() == foreignContext);
	assert(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) == EGL_TRUE);
	assert(eglDestroyContext(display, foreignContext) == EGL_TRUE);
	assert(eglDestroySurface(display, foreignSurface) == EGL_TRUE);
	assert(context.makeCurrent());
	shader.release();
	gles::version = 0;
	assert(context.close());
	assert(context.close());
	assert(eglQueryAPI() == EGL_OPENGL_API);
	assert(eglGetCurrentContext() == EGL_NO_CONTEXT);
	assert(context.initPbuffer(EGL_DEFAULT_DISPLAY, 4, 4));
	assert(context.close());
	assert(eglQueryAPI() == EGL_OPENGL_API);
	assert(eglBindAPI(previousApi) == EGL_TRUE);
}
