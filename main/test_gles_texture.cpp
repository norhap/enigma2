#include <lib/gdi/egl/shader/gtexture_shader.h>

#include <cassert>
#include <cstdint>
#include <cstdlib>

#ifdef NDEBUG
#error "GLES shader tests require assertions"
#endif

namespace
{
void checkTexturePixel(int x, int y, int red, int green, int blue, int alpha, int tolerance = 0)
{
	uint8_t pixel[4] = {};
	glReadPixels(x, 15 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(std::abs(pixel[0] - red) <= tolerance);
	assert(std::abs(pixel[1] - green) <= tolerance);
	assert(std::abs(pixel[2] - blue) <= tolerance);
	assert(std::abs(pixel[3] - alpha) <= tolerance);
}

GLuint makeTexture(int width, int height, const uint8_t *pixels)
{
	GLuint texture = 0;
	glGenTextures(1, &texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	assert(texture != 0 && glGetError() == GL_NO_ERROR);
	return texture;
}
}

void testGlesTexture()
{
	const uint8_t pixels[] = {
		255, 0, 0, 255, 0, 255, 0, 127,
		0, 0, 255, 128, 255, 255, 0, 0
	};
	const uint8_t bluePixel[] = {0, 0, 255, 255};
	const uint8_t premultipliedPixel[] = {128, 0, 0, 128};
	GLuint texture = makeTexture(2, 2, pixels);
	GLuint blue = makeTexture(1, 1, bluePixel);
	GLuint premultiplied = makeTexture(1, 1, premultipliedPixel);

	gTextureShader shader;
	assert(!shader.isInitialized());
	assert(shader.init());
	assert(shader.isInitialized());
	assert(!shader.init());
	shader.setResolution(16, 16);
	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, texture);
	checkTexturePixel(2, 2, 255, 0, 0, 255);
	checkTexturePixel(5, 2, 0, 255, 0, 127);
	checkTexturePixel(2, 5, 0, 0, 255, 128);
	checkTexturePixel(5, 5, 255, 255, 0, 0);
	checkTexturePixel(6, 2, 0, 0, 0, 0);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestMode(true, true, false));
	checkTexturePixel(5, 2, 0, 0, 0, 0);
	checkTexturePixel(2, 5, 0, 0, 255, 128);
	checkTexturePixel(5, 5, 0, 0, 0, 0);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestMode(true, false, true));
	checkTexturePixel(5, 2, 0, 0, 0, 0);
	checkTexturePixel(2, 5, 0, 0, 255, 128);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestMode(true, false, false));
	checkTexturePixel(5, 2, 0, 255, 0, 127);
	checkTexturePixel(5, 5, 0, 0, 0, 0);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, texture, 0.5f, 0, 0, 0.5f, 0, 1, 0.5f);
	checkTexturePixel(2, 2, 0, 255, 0, 64, 1);
	checkTexturePixel(5, 5, 0, 255, 0, 64, 1);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, true);
	checkTexturePixel(2, 2, 255, 255, 255, 255);
	checkTexturePixel(5, 2, 0, 0, 0, 127);
	shader.drawTexture(2, 2, 4, 4, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, false, 0, 0, -1, -1, true);
	checkTexturePixel(2, 2, 0, 0, 255, 255);

	glClear(GL_COLOR_BUFFER_BIT);
	glEnable(GL_SCISSOR_TEST);
	glScissor(2, 12, 2, 2);
	shader.drawTexture(2, 2, 4, 4, texture);
	glDisable(GL_SCISSOR_TEST);
	checkTexturePixel(2, 2, 255, 0, 0, 255);
	checkTexturePixel(4, 2, 0, 0, 0, 0);
	checkTexturePixel(2, 4, 0, 0, 0, 0);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 8, 8, texture, 1, 4, 1);
	checkTexturePixel(2, 2, 0, 0, 0, 0);
	checkTexturePixel(9, 2, 0, 255, 0, 127);
	checkTexturePixel(5, 5, 255, 0, 0, 255);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(4, 4, 4, 4, texture, 1, 4, 1, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, false, 2, 2, 8, 8);
	checkTexturePixel(4, 4, 255, 0, 0, 255);

	glClear(GL_COLOR_BUFFER_BIT);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, texture);
	glActiveTexture(GL_TEXTURE0);
	shader.drawTexture(2, 2, 4, 4, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, false, 0, 0, -1, -1, false, blue, 0.5f);
	checkTexturePixel(2, 2, 128, 0, 128, 255, 1);
	GLint activeTexture = 0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
	assert(activeTexture == GL_TEXTURE0);
	glActiveTexture(GL_TEXTURE1);
	GLint restoredTexture = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &restoredTexture);
	assert(static_cast<GLuint>(restoredTexture) == texture);
	glActiveTexture(GL_TEXTURE0);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, premultiplied, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, false, 0, 0, -1, -1, false, 0, 1, true);
	checkTexturePixel(2, 2, 255, 0, 0, 128, 1);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.drawTexture(2, 2, 4, 4, blue, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, false, 0, 0, -1, -1, false, premultiplied, 0.5f, false, true);
	checkTexturePixel(2, 2, 85, 0, 170, 192, 2);

	glClear(GL_COLOR_BUFFER_BIT);
	shader.setFramebufferResolution(16, 16);
	shader.drawTexture(2, 2, 4, 4, blue);
	checkTexturePixel(2, 13, 0, 0, 255, 255);
	checkTexturePixel(2, 2, 0, 0, 0, 0);
	shader.release();
	assert(!shader.isInitialized());
	assert(shader.init());
	shader.setResolution(16, 16);
	shader.drawTexture(1, 1, 1, 1, blue);
	checkTexturePixel(1, 1, 0, 0, 255, 255);
	shader.release();
	glDeleteTextures(1, &texture);
	glDeleteTextures(1, &blue);
	glDeleteTextures(1, &premultiplied);
	assert(glGetError() == GL_NO_ERROR);
}
