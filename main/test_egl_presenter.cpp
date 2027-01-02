#include <lib/gdi/egl/gegl_presenter.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/grc.h>
#include <lib/gdi/region.h>

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <vector>

#ifdef NDEBUG
#error "EGL presenter tests require assertions"
#endif

namespace
{
void checkPixel(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha)
{
	uint8_t pixel[4] = {};
	glReadPixels(4, 11, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == red && pixel[1] == green && pixel[2] == blue && pixel[3] == alpha);
}

void checkFullSurface(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha)
{
	uint8_t pixels[16 * 16 * 4] = {};
	glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	assert(glGetError() == GL_NO_ERROR);
	for (int i = 0; i < 16 * 16 * 4; i += 4)
		assert(pixels[i] == red && pixels[i + 1] == green &&
			pixels[i + 2] == blue && pixels[i + 3] == alpha);
}

GLuint boundTexture()
{
	GLint texture = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
	assert(glGetError() == GL_NO_ERROR);
	return static_cast<GLuint>(texture);
}

void testScaledSurface(gEGLPresenter &presenter)
{
	constexpr int sourceWidth = 1280, sourceHeight = 720;
	constexpr int outputWidth = 1920, outputHeight = 1080;
	const uint32_t colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffffff};
	std::vector<uint32_t> pixels(sourceWidth * sourceHeight);
	for (int y = 0; y < sourceHeight; ++y)
		for (int x = 0; x < sourceWidth; ++x)
			pixels[y * sourceWidth + x] = colors[(y >= sourceHeight / 2) * 2 + (x >= sourceWidth / 2)];

	gUnmanagedSurface surface(sourceWidth, sourceHeight, 32);
	surface.data = pixels.data();
	assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, outputWidth, outputHeight));
	assert(presenter.present(surface));
	const int xs[] = {0, 480, 1439, outputWidth - 1};
	const int ys[] = {0, 270, 809, outputHeight - 1};
	for (int y : ys) {
		for (int x : xs) {
			const uint32_t expected = colors[(y >= outputHeight / 2) * 2 + (x >= outputWidth / 2)];
			uint8_t pixel[4] = {};
			glReadPixels(x, outputHeight - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
			assert(glGetError() == GL_NO_ERROR);
			assert(pixel[0] == ((expected >> 16) & 0xff) && pixel[1] == ((expected >> 8) & 0xff) &&
				pixel[2] == (expected & 0xff) && pixel[3] == (expected >> 24));
		}
	}
	assert(presenter.stop());
}

void testGPUFill(gEGLPresenter &presenter)
{
	uint32_t pixels[] = {0xff010203, 0x80112233, 0x40445566, 0x00778899};
	gUnmanagedSurface surface(2, 2, 32);
	surface.data = pixels;
	assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
	assert(presenter.fillSurface(surface, gRegion(eRect(1, 0, 1, 1)), gRGB(10, 20, 30, 40)));
	assert(pixels[0] == 0xff010203 && pixels[1] == 0xd70a141e);
	assert(pixels[2] == 0x40445566 && pixels[3] == 0x00778899);
	pixels[0] = 0xffaabbcc;
	assert(presenter.fillSurface(surface, gRegion(eRect(1, 1, 1, 1)), gRGB(255, 0, 0)));
	assert(pixels[0] == 0xffaabbcc && pixels[3] == 0xffff0000);
	assert(presenter.present(surface));
	uint8_t pixel[4] = {};
	glReadPixels(2, 13, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == 0xaa && pixel[1] == 0xbb && pixel[2] == 0xcc && pixel[3] == 0xff);
	assert(!presenter.fillSurface(surface, gRegion(eRect(2, 1, 1, 1)), gRGB(0, 0, 0)));
	assert(pixels[0] == 0xffaabbcc && pixels[3] == 0xffff0000);
	assert(presenter.stop());
}

void testScenePresentation(gEGLPresenter &presenter)
{
	uint32_t pixels[] = {0xff010203, 0xff112233, 0xff445566, 0xff778899};
	uint32_t patchPixels[] = {0xffff0000, 0xff00ff00};
	gUnmanagedSurface surface(2, 2, 32);
	surface.data = pixels;
	gUnmanagedSurface patch(2, 1, 32);
	patch.data = patchPixels;
	const gRegion whole(eRect(0, 0, 2, 2));
	assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
	assert(!presenter.presentScene());
	assert(presenter.resetScene(surface));
	assert(presenter.blitScene(patch, -1, 0, whole));
	assert(pixels[0] == 0xff010203);
	assert(presenter.presentScene());
	uint8_t pixel[4] = {};
	glReadPixels(0, 15, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0 && pixel[3] == 255);
	assert(presenter.readScene(surface, whole));
	assert(pixels[0] == 0xff00ff00 && pixels[1] == 0xff112233);
	if (presenter.supportsExactBlend()) {
		patchPixels[0] = 0x80102030;
		gRGB expected(pixels[0]);
		expected.alpha_blend(gRGB(patchPixels[0]));
		assert(presenter.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), false, gEGLBlendMode::exact));
		assert(presenter.readScene(surface, whole));
		assert(pixels[0] == expected.value && pixels[1] == 0xff112233);
	}
	pixels[3] = 0xff0011aa;
	assert(presenter.updateScene(surface, gRegion(eRect(1, 1, 1, 1))));
	assert(presenter.presentScene());
	glReadPixels(15, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == 0 && pixel[1] == 0x11 && pixel[2] == 0xaa && pixel[3] == 0xff);
	pixels[0] = 0xffaabbcc;
	assert(presenter.resetScene(surface));
	pixels[0] = 0;
	assert(presenter.readScene(surface, whole));
	assert(pixels[0] == 0xffaabbcc && pixels[3] == 0xff0011aa);
	surface.stride = 1;
	assert(!presenter.resetScene(surface));
	assert(!presenter.presentScene());
	surface.stride = 2 * sizeof(uint32_t);
	assert(presenter.fillSurface(surface, gRegion(eRect(0, 0, 1, 1)), gRGB(1, 2, 3)));
	assert(pixels[0] == 0xff010203);
	assert(presenter.resetScene(surface));
	assert(presenter.presentScene());
	uint32_t resizedPixels[] = {0xff123456, 0xffabcdef, 0xff789abc};
	gUnmanagedSurface resized(3, 1, 32);
	resized.data = resizedPixels;
	assert(presenter.resetScene(resized));
	assert(!presenter.readScene(surface, whole));
	assert(presenter.presentScene());
	glReadPixels(0, 15, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	assert(pixel[0] == 0x12 && pixel[1] == 0x34 && pixel[2] == 0x56 && pixel[3] == 0xff);
	assert(presenter.stop());
}

void testSelectionPresentation(gEGLPresenter &presenter)
{
	std::vector<uint32_t> pixels(16 * 16, 0xff123456);
	gUnmanagedSurface surface(16, 16, 32);
	surface.data = pixels.data();
	assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
	assert(presenter.resetScene(surface));
	assert(presenter.captureSelectionBefore());
	gSelectionMotionSpec first;
	first.source = 1;
	first.from = eRect(0, 0, 16, 4);
	first.to = eRect(0, 4, 16, 4);
	first.bar.colors.push_back(gRGB(255, 0, 0));
	assert(presenter.beginSelectionMotion(first));
	assert(presenter.selectionActive() && presenter.selectionDeadline());

	gSelectionMotionSpec next = first;
	next.from = first.to;
	next.to = eRect(0, 8, 16, 4);
	assert(presenter.canRetargetSelection(next));
	gSelectionMotionSpec other = next;
	other.source = 2;
	assert(!presenter.canRetargetSelection(other));
	assert(presenter.captureSelectionBefore());
	assert(presenter.beginSelectionMotion(next));
	assert(presenter.selectionActive());
	assert(presenter.advanceSelectionMotion(presenter.selectionDeadline() + 1000001ULL));
	assert(!presenter.selectionActive());

	assert(presenter.captureSelectionBefore());
	assert(presenter.beginSelectionMotion(first));
	assert(presenter.selectionActive());
	assert(presenter.cancelSelectionMotion());
	assert(!presenter.selectionActive() && !presenter.selectionDeadline());

	// A list that changes its pixmap starts a new motion instead of a retarget.
	first.bar.colors.clear();
	first.bar.pixmap = new gPixmap(eSize(16, 4), 32, gPixmap::accelNever);
	first.bar.pixmapRect = eRect(0, 0, 16, 4);
	assert(presenter.captureSelectionBefore());
	assert(presenter.beginSelectionMotion(first));
	assert(presenter.selectionActive());
	assert(!presenter.canRetargetSelection(next));
	next.bar = first.bar;
	assert(presenter.canRetargetSelection(next));
	assert(presenter.cancelSelectionMotion());
	first.bar.pixmap = nullptr;
	first.bar.colors.push_back(gRGB(255, 0, 0));

	// A window in front is uploaded again for each retarget; its picture must match its size.
	first.window.picture = new gPixmap(eSize(8, 6), 32, gPixmap::accelNever);
	first.window.rect = eRect(12, 2, 8, 6);
	next.bar = first.bar;
	next.window = first.window;
	assert(presenter.captureSelectionBefore());
	assert(presenter.beginSelectionMotion(first));
	assert(presenter.canRetargetSelection(next));
	assert(presenter.captureSelectionBefore());
	assert(presenter.beginSelectionMotion(next));
	assert(presenter.cancelSelectionMotion());
	first.window.rect = eRect(0, 2, 7, 6);
	assert(presenter.captureSelectionBefore());
	assert(!presenter.beginSelectionMotion(first));
	assert(presenter.cancelSelectionMotion());
	first.window.picture = nullptr;

	assert(presenter.captureSelectionBefore());
	glEnable(0);
	assert(!presenter.beginSelectionMotion(first));
	assert(presenter.cancelSelectionMotion());
	assert(!presenter.selectionActive());
	assert(presenter.captureSelectionBefore());
	assert(presenter.beginSelectionMotion(first));
	assert(presenter.stop());
	assert(!presenter.selectionActive());
}

void checkPixelNear(int red, int green, int blue, int alpha)
{
	uint8_t pixel[4] = {};
	glReadPixels(4, 11, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	const int expected[] = {red, green, blue, alpha};
	for (int i = 0; i < 4; ++i)
		assert(std::abs(pixel[i] - expected[i]) <= 2);
}

void testFade(gEGLPresenter &presenter)
{
	uint32_t previousPixels[] = {0xffff0000, 0xffff0000, 0xffff0000, 0xffff0000};
	uint32_t nextPixel = 0xff0000ff;
	gUnmanagedSurface previous(2, 2, 32);
	previous.data = previousPixels;
	gUnmanagedSurface next(1, 1, 32);
	next.data = &nextPixel;
	const std::chrono::milliseconds duration(40);
	assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));

	// Without a previous frame there is nothing to fade from.
	assert(!presenter.presentFade(next, duration));
	assert(presenter.present(next));
	checkFullSurface(0, 0, 255, 255);

	// The surfaces have different sizes; both must cover the whole output.
	assert(presenter.captureFrame(previous));
	assert(presenter.beginTransition(next));
	assert(presenter.presentTransition(0.0f));
	checkFullSurface(255, 0, 0, 255);
	assert(presenter.presentTransition(0.5f));
	checkPixelNear(128, 0, 128, 255);
	assert(!presenter.presentTransition(1.5f));
	assert(presenter.presentTransition(1.0f));
	checkFullSurface(0, 0, 255, 255);
	assert(presenter.discardFrames());
	assert(!presenter.presentTransition(0.5f));

	// Fading to transparency keeps the color and halves the alpha over video.
	nextPixel = 0;
	assert(presenter.captureFrame(previous));
	assert(presenter.beginTransition(next));
	assert(presenter.presentTransition(0.5f));
	checkPixelNear(255, 0, 0, 128);
	assert(presenter.discardFrames());

	nextPixel = 0x80112233;
	assert(presenter.captureFrame(previous));
	const auto start = std::chrono::steady_clock::now();
	assert(presenter.presentFade(next, duration));
	assert(std::chrono::steady_clock::now() - start >= duration / 2);
	checkFullSurface(0x11, 0x22, 0x33, 0x80);
	assert(!presenter.presentFade(next, duration));

	assert(presenter.captureFrame(previous));
	assert(presenter.stop());
	assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
	assert(!presenter.presentFade(next, duration));
	assert(presenter.stop());
}
}

void testEglPresenter(gRC &rc)
{
	uint8_t pixel = 0;
	gRGB palette[] = {gRGB(200, 20, 10, 0), gRGB(5, 50, 100, 127)};
	gUnmanagedSurface surface(1, 1, 8);
	surface.data = &pixel;
	surface.clut.data = palette;
	surface.clut.colors = 2;
	gEGLPresenter presenter;
	assert(!presenter.present(surface));
	assert(!presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 0, 16));

	rc.invoke([&]() {
		gEGLGraphicsInfo graphics;
		assert(!presenter.getGraphicsInfo(graphics));
		assert(gles::version == 0);
		assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(presenter.getGraphicsInfo(graphics));
		assert(!graphics.eglVersion.empty() && !graphics.glesVersion.empty());
		assert(!graphics.vendor.empty() && !graphics.renderer.empty());
		assert(graphics.surfaceWidth == 16 && graphics.surfaceHeight == 16);
		assert(gles::version == 2);
		assert(!presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(presenter.present(surface));
		checkPixel(200, 20, 10, 255);
		const GLuint first = boundTexture();
		assert(first && glIsTexture(first));
		assert(presenter.present(surface));
		assert(boundTexture() == first);
		pixel = 1;
		assert(presenter.present(surface));
		assert(boundTexture() != first);
		checkPixel(5, 50, 100, 128);

		glDisable(GL_SCISSOR_TEST);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glClearColor(0, 1, 0, 1);
		glClear(GL_COLOR_BUFFER_BIT);
		checkFullSurface(0, 255, 0, 255);
		assert(presenter.present(surface));
		checkFullSurface(5, 50, 100, 128);
	});

	assert(!presenter.present(surface));
	assert(!presenter.stop());

	rc.invoke([&]() {
		surface.stride = 0;
		assert(!presenter.present(surface));
		checkPixel(5, 50, 100, 128);
		surface.stride = 1;
		assert(presenter.present(surface));
		checkPixel(5, 50, 100, 128);

		uint32_t argb = 0xff123456;
		gUnmanagedSurface surface32(1, 1, 32);
		surface32.data = &argb;
		assert(presenter.present(surface32));
		checkPixel(0x12, 0x34, 0x56, 255);

		const EGLDisplay display = eglGetCurrentDisplay();
		assert(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) == EGL_TRUE);
		assert(presenter.present(surface));
		checkPixel(5, 50, 100, 128);
		assert(presenter.stop());
		assert(eglGetCurrentContext() == EGL_NO_CONTEXT);
		assert(gles::version == 0);
		assert(presenter.stop());

		assert(presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(presenter.present(surface));
		checkPixel(5, 50, 100, 128);
		assert(presenter.stop());
		assert(gles::version == 0);
		testScaledSurface(presenter);
		testGPUFill(presenter);
		testScenePresentation(presenter);
		testSelectionPresentation(presenter);
		testFade(presenter);
	});
}
