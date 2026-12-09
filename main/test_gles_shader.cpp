#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <lib/gdi/accel.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/egl/shader/gtext_shader.h>

#include <cassert>
#include <cstdint>
#include <limits>

#ifdef NDEBUG
#error "GLES shader tests require assertions"
#endif

namespace
{
void checkPixel(int x, int y, uint8_t red, uint8_t alpha)
{
	uint8_t pixel[4] = {};
	glReadPixels(x, 15 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == red && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == alpha);
}
}

void testGlesShader()
{
	EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	assert(display != EGL_NO_DISPLAY);
	assert(eglInitialize(display, nullptr, nullptr) == EGL_TRUE);
	assert(eglBindAPI(EGL_OPENGL_ES_API) == EGL_TRUE);
	const EGLint configAttributes[] = {
		EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
		EGL_NONE
	};
	EGLConfig config;
	EGLint count = 0;
	assert(eglChooseConfig(display, configAttributes, &config, 1, &count) == EGL_TRUE && count == 1);
	const EGLint surfaceAttributes[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
	EGLSurface surface = eglCreatePbufferSurface(display, config, surfaceAttributes);
	assert(surface != EGL_NO_SURFACE);
	const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
	EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
	assert(context != EGL_NO_CONTEXT);
	assert(eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);
	gles::version = 2;

	gAccel accel;
	gFontAtlas atlas;
	assert(atlas.init(8, 8));
	const uint8_t mask[] = {0, 255, 255, 0};
	glyph_uv uv = {};
	assert(atlas.addGlyph(1, 2, 2, 2, mask, uv));

	GLuint texture = 0;
	glGenTextures(1, &texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 8, 8, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, atlas.getPixmap()->surface->data);
	assert(glGetError() == GL_NO_ERROR);

	gTextShader shader;
	assert(shader.init());
	assert(!shader.init());
	assert(shader.drawBatchChecked(nullptr, 0));
	assert(!shader.drawBatchChecked(nullptr, 24));
	const float invalidBatch[24] = {};
	assert(!shader.drawBatchChecked(invalidBatch, 23));
	assert(!shader.drawBatchChecked(invalidBatch, std::numeric_limits<size_t>::max()));
	glViewport(0, 0, 16, 16);
	glDisable(GL_BLEND);
	glClearColor(0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT);
	shader.setResolution(16, 16);
	shader.drawGlyph(4, 5, uv, 1, 0, 0, 1);
	glFinish();
	assert(glGetError() == GL_NO_ERROR);
	checkPixel(3, 5, 0, 0);
	checkPixel(4, 5, 255, 0);
	checkPixel(5, 5, 255, 255);
	checkPixel(4, 6, 255, 255);
	checkPixel(5, 6, 255, 0);

	shader.drawGlyph(8, 5, uv, 1, 0, 0, 0.5f);
	glFinish();
	uint8_t pixel[4] = {};
	glReadPixels(9, 10, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 0);
	assert(pixel[3] >= 127 && pixel[3] <= 128);

	shader.release();
	glDeleteTextures(1, &texture);
	assert(glGetError() == GL_NO_ERROR);
	gles::version = 0;
	assert(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) == EGL_TRUE);
	assert(eglDestroyContext(display, context) == EGL_TRUE);
	assert(eglDestroySurface(display, surface) == EGL_TRUE);
	assert(eglTerminate(display) == EGL_TRUE);
}
