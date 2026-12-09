#include <lib/gdi/egl/gegl_renderer.h>

#include <cassert>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

#ifdef NDEBUG
#error "EGL renderer tests require assertions"
#endif

namespace
{
void checkPixel(int x, int y, uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha)
{
	uint8_t pixel[4] = {};
	glReadPixels(x, 15 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == red && pixel[1] == green && pixel[2] == blue && pixel[3] == alpha);
}

GLuint boundTexture()
{
	GLint texture = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
	assert(glGetError() == GL_NO_ERROR);
	return static_cast<GLuint>(texture);
}

void testContextLoss()
{
	const EGLDisplay display = eglGetCurrentDisplay();
	const EGLContext original = eglGetCurrentContext();
	const EGLSurface originalDraw = eglGetCurrentSurface(EGL_DRAW);
	const EGLSurface originalRead = eglGetCurrentSurface(EGL_READ);
	EGLint configId = 0;
	assert(eglQueryContext(display, original, EGL_CONFIG_ID, &configId) == EGL_TRUE);
	const EGLint configAttributes[] = {EGL_CONFIG_ID, configId, EGL_NONE};
	EGLConfig config;
	EGLint count = 0;
	assert(eglChooseConfig(display, configAttributes, &config, 1, &count) == EGL_TRUE && count == 1);
	const EGLint surfaceAttributes[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
	const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
	const EGLSurface surface = eglCreatePbufferSurface(display, config, surfaceAttributes);
	const EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
	assert(surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT);
	assert(eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);
	glViewport(0, 0, 16, 16);

	uint8_t pixel = 42;
	gUnmanagedSurface source(1, 1, 8);
	source.data = &pixel;
	gEGLRenderer renderer;
	assert(renderer.init(16, 16));
	assert(renderer.drawSurface(source, 1, 1, 1, 1));
	checkPixel(1, 1, 42, 42, 42, 255);
	assert(eglMakeCurrent(display, originalDraw, originalRead, original) == EGL_TRUE);
	assert(!renderer.drawSurface(source, 1, 1, 1, 1));
	assert(!renderer.release());
	assert(eglDestroyContext(display, context) == EGL_TRUE);
	assert(eglDestroySurface(display, surface) == EGL_TRUE);

	GLuint sentinel = 0;
	glGenTextures(1, &sentinel);
	glBindTexture(GL_TEXTURE_2D, sentinel);
	assert(renderer.contextLost());
	assert(glIsTexture(sentinel));
	assert(renderer.init(16, 16));
	assert(renderer.drawSurface(source, 2, 2, 1, 1));
	checkPixel(2, 2, 42, 42, 42, 255);
	assert(renderer.release());
	assert(glIsTexture(sentinel));
	glDeleteTextures(1, &sentinel);
	assert(glGetError() == GL_NO_ERROR);
}
}

void testEglRenderer()
{
	uint8_t pixel = 0;
	gRGB palette[] = {gRGB(200, 20, 10, 0), gRGB(5, 50, 100, 127)};
	gUnmanagedSurface source(1, 1, 8);
	source.data = &pixel;
	source.clut.data = palette;
	source.clut.colors = 2;
	gEGLRenderer renderer;
	assert(!renderer.drawSurface(source, 1, 1, 1, 1));
	assert(!renderer.init(0, 16));
	assert(renderer.init(16, 16));
	assert(!renderer.init(16, 16));

	glClear(GL_COLOR_BUFFER_BIT);
	assert(renderer.drawSurface(source, 1, 1, 1, 1));
	checkPixel(1, 1, 200, 20, 10, 255);
	const GLuint first = boundTexture();
	assert(first && glIsTexture(first));
	assert(renderer.drawSurface(source, 2, 1, 1, 1));
	assert(boundTexture() == first);
	checkPixel(2, 1, 200, 20, 10, 255);

	palette[0] = gRGB(10, 200, 20, 0);
	assert(renderer.drawSurface(source, 3, 1, 1, 1));
	const GLuint changedPalette = boundTexture();
	assert(changedPalette && changedPalette != first);
	checkPixel(3, 1, 10, 200, 20, 255);
	pixel = 1;
	assert(renderer.drawSurface(source, 4, 1, 1, 1));
	const GLuint changedPixels = boundTexture();
	assert(changedPixels && changedPixels != changedPalette);
	checkPixel(4, 1, 5, 50, 100, 128);

	uint32_t argb = 0xff123456;
	gUnmanagedSurface surface32(1, 1, 32);
	surface32.data = &argb;
	assert(renderer.drawSurface(surface32, 5, 1, 1, 1));
	checkPixel(5, 1, 0x12, 0x34, 0x56, 255);
	assert(boundTexture() == 0);

	std::vector<uint8_t> largePixels(512 * 513, 42);
	gUnmanagedSurface large(512, 513, 8);
	large.data = largePixels.data();
	assert(renderer.drawSurface(large, 6, 1, 1, 1));
	checkPixel(6, 1, 42, 42, 42, 255);
	assert(boundTexture() == 0);

	assert(!renderer.drawSurface(source, 0, 0, 0, 1));
	assert(!renderer.drawSurface(source, 0, 0, std::numeric_limits<float>::infinity(), 1));
	gUnmanagedSurface invalid(1, 1, 8);
	assert(!renderer.drawSurface(invalid, 0, 0, 1, 1));
	glEnable(static_cast<GLenum>(0xffffffff));
	assert(!renderer.drawSurface(source, 7, 1, 1, 1));
	assert(renderer.drawSurface(source, 7, 1, 1, 1));
	checkPixel(7, 1, 5, 50, 100, 128);

	bool otherThreadResult = true;
	std::thread other([&] { otherThreadResult = renderer.drawSurface(source, 1, 1, 1, 1); });
	other.join();
	assert(!otherThreadResult);
	assert(renderer.release());
	assert(!glIsTexture(first) && !glIsTexture(changedPalette) && !glIsTexture(changedPixels));
	assert(renderer.release());
	assert(glGetError() == GL_NO_ERROR);
	testContextLoss();
}
