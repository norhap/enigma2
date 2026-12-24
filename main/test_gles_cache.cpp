#include <EGL/egl.h>
#include <lib/gdi/egl/gtexture_cache.h>
#include <lib/gdi/egl/shader/gtexture_shader.h>

#include <cassert>
#include <cstdint>
#include <vector>

#ifdef NDEBUG
#error "GLES shader tests require assertions"
#endif

namespace
{
void checkCachePixel(int x, int y, uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha)
{
	uint8_t pixel[4] = {};
	glReadPixels(x, 15 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == red && pixel[1] == green && pixel[2] == blue && pixel[3] == alpha);
}

void testContextLoss()
{
	EGLDisplay display = eglGetCurrentDisplay();
	EGLContext originalContext = eglGetCurrentContext();
	EGLSurface originalDraw = eglGetCurrentSurface(EGL_DRAW);
	EGLSurface originalRead = eglGetCurrentSurface(EGL_READ);
	EGLint configId = 0;
	assert(eglQueryContext(display, originalContext, EGL_CONFIG_ID, &configId) == EGL_TRUE);
	const EGLint configAttributes[] = {EGL_CONFIG_ID, configId, EGL_NONE};
	EGLConfig config;
	EGLint count = 0;
	assert(eglChooseConfig(display, configAttributes, &config, 1, &count) == EGL_TRUE && count == 1);
	const EGLint surfaceAttributes[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
	const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};

	EGLSurface surface = eglCreatePbufferSurface(display, config, surfaceAttributes);
	EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
	assert(surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT);
	assert(eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);

	uint8_t pixel = 42;
	gUnmanagedSurface source(1, 1, 8);
	source.data = &pixel;
	gTextureCache cache;
	assert(cache.getTexture(source) != 0);
	assert(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) == EGL_TRUE);
	assert(eglDestroyContext(display, context) == EGL_TRUE);
	assert(eglDestroySurface(display, surface) == EGL_TRUE);
	cache.contextLost();

	surface = eglCreatePbufferSurface(display, config, surfaceAttributes);
	context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
	assert(surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT);
	assert(eglMakeCurrent(display, surface, surface, context) == EGL_TRUE);
	GLuint sentinel = 0;
	glGenTextures(1, &sentinel);
	glBindTexture(GL_TEXTURE_2D, sentinel);
	const GLuint replacement = cache.getTexture(source);
	assert(replacement && replacement != sentinel && glIsTexture(replacement));
	assert(cache.clear());
	assert(glIsTexture(sentinel) && !glIsTexture(replacement));
	glDeleteTextures(1, &sentinel);
	assert(glGetError() == GL_NO_ERROR);
	assert(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) == EGL_TRUE);
	assert(eglDestroyContext(display, context) == EGL_TRUE);
	assert(eglDestroySurface(display, surface) == EGL_TRUE);
	assert(eglMakeCurrent(display, originalDraw, originalRead, originalContext) == EGL_TRUE);
}
}

void testGlesCache()
{
	gTextureShader shader;
	assert(shader.init());
	shader.setResolution(16, 16);
	gTextureCache cache;
	uint8_t pixels[] = {0, 1, 99, 1, 0, 99};
	gRGB palette[] = {gRGB(200, 20, 10, 0), gRGB(5, 50, 100, 127)};
	gUnmanagedSurface source(2, 2, 8);
	source.data = pixels;
	source.stride = 3;
	source.clut.data = palette;
	source.clut.colors = 2;
	const GLuint original = cache.getTexture(source);
	assert(original && glIsTexture(original));

	uint8_t samePixels[] = {0, 1, 1, 0};
	gRGB samePalette[] = {gRGB(200, 20, 10, 0), gRGB(5, 50, 100, 127)};
	gUnmanagedSurface equivalent(2, 2, 8);
	equivalent.data = samePixels;
	equivalent.clut.data = samePalette;
	equivalent.clut.colors = 2;
	assert(cache.getTexture(equivalent) == original);
	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 2, 2, original);
	checkCachePixel(2, 2, 200, 20, 10, 255);
	checkCachePixel(3, 2, 5, 50, 100, 128);

	palette[0] = gRGB(10, 200, 20, 0);
	const GLuint changedPalette = cache.getTexture(source);
	assert(changedPalette && changedPalette != original);
	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 2, 2, changedPalette);
	checkCachePixel(2, 2, 10, 200, 20, 255);
	pixels[0] = 1;
	const GLuint changedPixels = cache.getTexture(source);
	assert(changedPixels && changedPixels != changedPalette);
	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 2, 2, changedPixels);
	checkCachePixel(2, 2, 5, 50, 100, 128);
	assert(cache.getTexture(equivalent) == original);
	source.stride = 1;
	assert(!cache.getTexture(source));
	source.stride = -3;
	assert(!cache.getTexture(source));
	source.stride = 3;
	source.clut.colors = -1;
	assert(!cache.getTexture(source));
	source.clut.colors = 257;
	assert(!cache.getTexture(source));
	source.clut.colors = 2;
	assert(cache.getTexture(equivalent) == original);
	source.x = 262145;
	source.y = 1;
	source.stride = source.x;
	assert(!cache.getTexture(source));
	assert(cache.clear());
	assert(!glIsTexture(original) && !glIsTexture(changedPalette) && !glIsTexture(changedPixels));

	uint32_t rgbaPixels[] = {0x80112233, 0xff445566, 0xdeadbeef, 0x00778899, 0xffaabbcc, 0xdeadbeef};
	gUnmanagedSurface rgba(2, 2, 32);
	rgba.data = rgbaPixels;
	rgba.stride = 3 * sizeof(uint32_t);
	const GLuint rgbaOriginal = cache.getTexture(rgba);
	assert(rgbaOriginal && glIsTexture(rgbaOriginal));
	uint32_t packedPixels[] = {0x80112233, 0xff445566, 0x00778899, 0xffaabbcc};
	gUnmanagedSurface packed(2, 2, 32);
	packed.data = packedPixels;
	assert(cache.getTexture(packed) == rgbaOriginal);
	rgbaPixels[2] = 0;
	assert(cache.getTexture(rgba) == rgbaOriginal);
	rgbaPixels[0] = 0x40112233;
	const GLuint rgbaChanged = cache.getTexture(rgba);
	assert(rgbaChanged && rgbaChanged != rgbaOriginal);
	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 2, 2, rgbaChanged);
	checkCachePixel(2, 2, 0x11, 0x22, 0x33, 0x40);
	assert(cache.getTexture(packed) == rgbaOriginal);
	rgba.stride = 7;
	assert(!cache.getTexture(rgba));
	assert(cache.clear());
	assert(!glIsTexture(rgbaOriginal) && !glIsTexture(rgbaChanged));

	uint8_t index = 0;
	gUnmanagedSurface single(1, 1, 8);
	single.data = &index;
	const GLuint noPalette = cache.getTexture(single);
	single.clut.data = palette;
	single.clut.colors = 0;
	const GLuint emptyPalette = cache.getTexture(single);
	assert(noPalette && emptyPalette && noPalette != emptyPalette);
	single.clut.data = nullptr;
	assert(cache.getTexture(single) == noPalette);
	assert(cache.clear());

	GLuint ids[64] = {};
	for (int i = 0; i < 64; ++i) {
		index = static_cast<uint8_t>(i);
		ids[i] = cache.getTexture(single);
		assert(ids[i]);
	}
	index = 0;
	assert(cache.getTexture(single) == ids[0]);
	index = 64;
	const GLuint newest = cache.getTexture(single);
	assert(newest && glIsTexture(ids[0]) && !glIsTexture(ids[1]));
	assert(cache.clear());
	assert(!glIsTexture(ids[0]) && !glIsTexture(newest));

	std::vector<uint8_t> largePixels(512 * 512, 0);
	gRGB oneColor[] = {gRGB(255, 0, 0, 0)};
	gUnmanagedSurface large(512, 512, 8);
	large.data = largePixels.data();
	large.clut.data = oneColor;
	large.clut.colors = 1;
	GLuint largeIds[13] = {};
	for (int i = 0; i < 13; ++i) {
		largePixels[0] = static_cast<uint8_t>(i);
		largeIds[i] = cache.getTexture(large);
		assert(largeIds[i]);
	}
	assert(!glIsTexture(largeIds[0]) && glIsTexture(largeIds[1]) && glIsTexture(largeIds[12]));
	assert(cache.clear());

	std::vector<uint32_t> largeRgbaPixels(512 * 512, 0);
	gUnmanagedSurface largeRgba(512, 512, 32);
	largeRgba.data = largeRgbaPixels.data();
	GLuint largeRgbaIds[9] = {};
	for (int i = 0; i < 9; ++i) {
		largeRgbaPixels[0] = static_cast<uint32_t>(i);
		largeRgbaIds[i] = cache.getTexture(largeRgba);
		assert(largeRgbaIds[i]);
	}
	assert(!glIsTexture(largeRgbaIds[0]) && glIsTexture(largeRgbaIds[1]) && glIsTexture(largeRgbaIds[8]));
	assert(cache.clear());
	shader.release();
	assert(glGetError() == GL_NO_ERROR);
	testContextLoss();
}
