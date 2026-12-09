#include <lib/gdi/egl/gtexture_upload.h>
#include <lib/gdi/egl/shader/gtexture_shader.h>
#include <lib/gdi/gpixmap.h>

#include <cassert>
#include <cstdint>
#include <cstring>

#ifdef NDEBUG
#error "GLES shader tests require assertions"
#endif

namespace
{
void checkUploadPixel(int x, int y, uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha)
{
	uint8_t pixel[4] = {};
	glReadPixels(x, 15 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == red && pixel[1] == green && pixel[2] == blue && pixel[3] == alpha);
}

void drawUpload(gTextureShader &shader, GLuint texture)
{
	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 2, 2, texture);
}
}

void testGlesUpload()
{
	gTextureShader shader;
	assert(shader.init());
	shader.setResolution(16, 16);

	uint8_t bgra[24] = {};
	const uint32_t pixels32[] = {0xffff0000, 0x8000ff00, 0x400000ff, 0x00ffffff};
	std::memcpy(bgra, pixels32, 8);
	std::memcpy(bgra + 12, pixels32 + 2, 8);
	gUnmanagedSurface surface32(2, 2, 32);
	surface32.data = bgra;
	surface32.stride = 12;

	GLuint sentinel = 0;
	glGenTextures(1, &sentinel);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, sentinel);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
	GLuint texture = uploadSurfaceTexture(surface32);
	assert(texture != 0);
	GLint value = 0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &value);
	assert(value == GL_TEXTURE1);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &value);
	assert(static_cast<GLuint>(value) == sentinel);
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &value);
	assert(value == 8);
	glActiveTexture(GL_TEXTURE0);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	drawUpload(shader, texture);
	checkUploadPixel(2, 2, 255, 0, 0, 255);
	checkUploadPixel(3, 2, 0, 255, 0, 128);
	checkUploadPixel(2, 3, 0, 0, 255, 64);
	checkUploadPixel(3, 3, 255, 255, 255, 0);
	const uint32_t black = 0xff000000;
	std::memcpy(bgra, &black, sizeof(black));
	drawUpload(shader, texture);
	checkUploadPixel(2, 2, 255, 0, 0, 255);
	GLuint updated = uploadSurfaceTexture(surface32);
	assert(updated != 0);
	drawUpload(shader, updated);
	checkUploadPixel(2, 2, 0, 0, 0, 255);
	glDeleteTextures(1, &texture);
	glDeleteTextures(1, &updated);

	uint8_t bgr565[12] = {};
	const uint16_t pixels16[] = {bswap_16(0x001f), bswap_16(0x07e0), bswap_16(0xf800), bswap_16(0xffff)};
	std::memcpy(bgr565, pixels16, 4);
	std::memcpy(bgr565 + 6, pixels16 + 2, 4);
	gUnmanagedSurface surface16(2, 2, 16);
	surface16.data = bgr565;
	surface16.stride = 6;
	texture = uploadSurfaceTexture(surface16);
	assert(texture != 0);
	drawUpload(shader, texture);
	checkUploadPixel(2, 2, 255, 0, 0, 255);
	checkUploadPixel(3, 2, 0, 255, 0, 255);
	checkUploadPixel(2, 3, 0, 0, 255, 255);
	checkUploadPixel(3, 3, 255, 255, 255, 255);
	glDeleteTextures(1, &texture);

	uint8_t indices[] = {0, 1, 9, 7, 0, 9};
	gRGB palette[] = {gRGB(200, 20, 10, 0), gRGB(5, 50, 100, 127)};
	gUnmanagedSurface surface8(2, 2, 8);
	surface8.data = indices;
	surface8.stride = 3;
	surface8.clut.data = palette;
	surface8.clut.colors = 2;
	texture = uploadSurfaceTexture(surface8);
	assert(texture != 0);
	drawUpload(shader, texture);
	checkUploadPixel(2, 2, 200, 20, 10, 255);
	checkUploadPixel(3, 2, 5, 50, 100, 128);
	checkUploadPixel(2, 3, 7, 7, 7, 255);
	checkUploadPixel(3, 3, 200, 20, 10, 255);
	glDeleteTextures(1, &texture);

	uint8_t luminance[] = {0, 128, 9, 255, 16, 9};
	surface8.data = luminance;
	surface8.clut.data = nullptr;
	surface8.clut.colors = 0;
	texture = uploadSurfaceTexture(surface8);
	assert(texture != 0);
	drawUpload(shader, texture);
	checkUploadPixel(2, 2, 0, 0, 0, 255);
	checkUploadPixel(3, 2, 128, 128, 128, 255);
	checkUploadPixel(2, 3, 255, 255, 255, 255);
	checkUploadPixel(3, 3, 16, 16, 16, 255);
	glDeleteTextures(1, &texture);

	surface8.stride = 1;
	assert(!uploadSurfaceTexture(surface8));
	surface8.stride = -3;
	assert(!uploadSurfaceTexture(surface8));
	surface8.stride = 3;
	surface8.data = nullptr;
	assert(!uploadSurfaceTexture(surface8));
	surface8.data = indices;
	surface8.clut.data = palette;
	surface8.clut.colors = -1;
	assert(!uploadSurfaceTexture(surface8));
	surface8.clut.colors = 257;
	assert(!uploadSurfaceTexture(surface8));
	surface8.clut.data = nullptr;
	surface8.bypp = 2;
	assert(!uploadSurfaceTexture(surface8));
	surface8.bypp = 1;
	surface8.bpp = 24;
	assert(!uploadSurfaceTexture(surface8));
	surface8.bpp = 8;
	surface8.x = 0;
	assert(!uploadSurfaceTexture(surface8));
	surface8.x = 1048576;
	surface8.stride = 1048576;
	assert(!uploadSurfaceTexture(surface8));

	shader.release();
	glDeleteTextures(1, &sentinel);
	assert(glGetError() == GL_NO_ERROR);
}
