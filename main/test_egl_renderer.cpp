#include <lib/gdi/egl/gegl_renderer.h>
#include <lib/gdi/egl/ganimationeffects.h>
#include <lib/gdi/egl/ganimationstyles.h>
#include <lib/gdi/egl/gselectionmotion.h>
#include <lib/gdi/egl/gselectiongesture.h>
#include <lib/gdi/egl/gscene_readback.h>
#include <lib/gdi/egl/gegl_traffic_stats.h>
#include <lib/gdi/drawing.h>
#include <lib/gdi/region.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <thread>
#include <vector>

#ifdef NDEBUG
#error "EGL renderer tests require assertions"
#endif

void setAnimation_current(int animation);
void setAnimation_speed(int speed);
void setAnimation_current_listbox(int mode);

namespace
{
void testTrafficIntervals()
{
	using Clock = std::chrono::steady_clock;
	const Clock::time_point start{};
	gEGLTrafficStats stats;
	stats.sceneUploadBytes = 100;
	stats.sceneUploadOps = 1;
	stats.flushes = 1;
	gEGLTrafficWindow window;
	gEGLTrafficSnapshot delta;
	uint64_t elapsed = 0;
	assert(!window.sample(start, snapshotEGLTraffic(stats), delta, elapsed));
	stats.sceneReadBytes = 40;
	stats.sceneReadOps = 1;
	stats.atlasUploadBytes = 25;
	stats.atlasUploadOps = 1;
	stats.flushes = 3;
	assert(!window.sample(start + std::chrono::milliseconds(4999), snapshotEGLTraffic(stats), delta, elapsed));
	assert(window.sample(start + std::chrono::seconds(5), snapshotEGLTraffic(stats), delta, elapsed));
	assert(elapsed == 5000 && delta.flushes == 3);
	assert(delta.sceneUpload.units == 100 && delta.sceneUpload.ops == 1);
	assert(delta.sceneRead.units == 40 && delta.sceneRead.ops == 1);
	assert(delta.atlasUpload.units == 25 && delta.atlasUpload.ops == 1);

	stats.sceneReadBytes += 20;
	stats.sceneReadOps += 1;
	stats.flushes += 1;
	const size_t rectangle = static_cast<size_t>(gEGLCpuDraw::rectangle);
	stats.cpuDrawPixels[rectangle] = 64;
	stats.cpuDrawOps[rectangle] = 2;
	assert(window.sample(start + std::chrono::seconds(12), snapshotEGLTraffic(stats), delta, elapsed));
	assert(elapsed == 7000 && delta.flushes == 1);
	assert(delta.sceneUpload.units == 0 && delta.atlasUpload.units == 0);
	assert(delta.sceneRead.units == 20 && delta.sceneRead.ops == 1);
	assert(delta.cpuDraw[rectangle].units == 64 && delta.cpuDraw[rectangle].ops == 2);
	assert(delta.cpuDraw[static_cast<size_t>(gEGLCpuDraw::fill)].ops == 0);
}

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

void testCompactSceneReadback()
{
	eRect bounds;
	const gRegion whole(eRect(0, 0, 10, 2));
	const gRegion atLimit = whole - gRegion(eRect(3, 0, 2, 2));
	assert(compactSceneReadback(atLimit, 16 * 4, bounds));
	assert(bounds == eRect(0, 0, 10, 2));
	const gRegion overLimit = whole - gRegion(eRect(3, 0, 5, 1));
	assert(!compactSceneReadback(overLimit, 15 * 4, bounds));
	assert(!compactSceneReadback(whole, 20 * 4, bounds));

	const gRegion large(eRect(0, 0, 2048, 2048));
	const gRegion atByteLimit = large - gRegion(eRect(1, 1, 512, 512));
	assert(compactSceneReadback(atByteLimit, (2048 * 2048 - 512 * 512) * 4, bounds));
	const gRegion overByteLimit = large - gRegion(eRect(1, 1, 1025, 256));
	assert(!compactSceneReadback(overByteLimit, (2048 * 2048 - 1025 * 256) * 4, bounds));
}

void testSceneFrameCapture(gEGLRenderer &renderer)
{
	uint32_t sourcePixels[6] = {0xff010203, 0xff112233, 0xff445566, 0xff778899, 0xffaabbcc, 0xffddeeff};
	gUnmanagedSurface source(3, 2, 32);
	source.data = sourcePixels;
	source.stride = 3 * sizeof(uint32_t);
	assert(!renderer.captureSceneFrame(source));
	assert(renderer.createScene(source));

	gUnmanagedSurface wrongSize(2, 2, 32);
	wrongSize.data = sourcePixels;
	wrongSize.stride = 2 * sizeof(uint32_t);
	assert(!renderer.captureSceneFrame(wrongSize));
	assert(!renderer.hasFrames());

	// The start of a transition comes from the retained scene, so the CPU surface is not needed.
	assert(renderer.captureSceneFrame(source));
	assert(renderer.hasFrames());
	uint32_t nextPixels[6] = {0xff000000, 0xff000000, 0xff000000, 0xff000000, 0xff000000, 0xff000000};
	gUnmanagedSurface next(3, 2, 32);
	next.data = nextPixels;
	next.stride = 3 * sizeof(uint32_t);
	assert(renderer.prepareTransition(next));
	assert(renderer.discardFrames() && !renderer.hasFrames());

	// The end of a transition can come from the retained scene as well, once it has a start.
	assert(!renderer.prepareSceneTransition());
	assert(renderer.captureSceneFrame(source));
	assert(renderer.prepareSceneTransition() && !renderer.prepareSceneTransition());
	assert(renderer.discardFrames() && !renderer.hasFrames());
}

void testSceneReset(gEGLRenderer &renderer)
{
	uint32_t pixels[] = {0xff010203, 0x80112233, 0xdeadbeef, 0xff445566, 0x00778899, 0xdeadbeef};
	gUnmanagedSurface surface(2, 2, 32);
	surface.data = pixels;
	surface.stride = 3 * sizeof(uint32_t);
	assert(renderer.resetScene(surface));
	pixels[0] = 0xffabcdef;
	pixels[4] = 0x80402010;
	assert(renderer.resetScene(surface));
	uint32_t output[] = {0, 0, 0xcafef00d, 0, 0, 0xcafef00d};
	gUnmanagedSurface result(2, 2, 32);
	result.data = output;
	result.stride = 3 * sizeof(uint32_t);
	assert(renderer.readScene(result));
	for (int index : {0, 1, 3, 4})
		assert(output[index] == pixels[index]);
	assert(output[2] == 0xcafef00d && output[5] == 0xcafef00d);
	pixels[0] = 0xff012345;
	assert(renderer.resetScene(surface, true));
	// Inspect the old contents before overwriting to verify that no upload occurred.
	assert(renderer.readScene(result));
	assert(output[0] == 0xffabcdef);
	gUnmanagedSurface replacement(2, 2, 32);
	replacement.data = pixels;
	replacement.stride = surface.stride;
	assert(renderer.blitScene(replacement, 0, 0, gRegion(eRect(0, 0, 2, 2))));
	assert(renderer.readScene(result));
	for (int index : {0, 1, 3, 4})
		assert(output[index] == pixels[index]);
	pixels[4] = 0xff56789a;
	assert(renderer.resetScene(surface));
	assert(renderer.readScene(result));
	assert(output[4] == pixels[4]);
	surface.stride = 1;
	assert(!renderer.resetScene(surface, true));
	assert(!renderer.readScene(result));
	surface.stride = 3 * sizeof(uint32_t);
	assert(renderer.resetScene(surface));
	glEnable(static_cast<GLenum>(0xffffffff));
	assert(!renderer.resetScene(surface));
	assert(!renderer.readScene(result));
	assert(renderer.resetScene(surface));
	assert(renderer.readScene(result));
	assert(output[0] == pixels[0] && output[4] == pixels[4]);
	gUnmanagedSurface resized(1, 1, 32);
	resized.data = pixels;
	assert(renderer.resetScene(resized));
	assert(!renderer.readScene(result));
	assert(renderer.destroyScene());
}

static std::array<uint8_t, 8> readBoundFramebuffer()
{
	std::array<uint8_t, 8> pixels{};
	glReadPixels(0, 0, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	assert(glGetError() == GL_NO_ERROR);
	return pixels;
}

static std::array<uint8_t, 8> readTextureRgba(GLuint texture)
{
	GLint previous = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
	GLuint framebuffer = 0;
	glGenFramebuffers(1, &framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
	const auto pixels = readBoundFramebuffer();
	glBindFramebuffer(GL_FRAMEBUFFER, previous);
	glDeleteFramebuffers(1, &framebuffer);
	return pixels;
}

// Scene contents as RGBA bytes, the same layout glReadPixels returns for a texture.
static std::array<uint8_t, 8> sceneRgba(gEGLRenderer &renderer)
{
	uint32_t output[2] = {};
	gUnmanagedSurface result(2, 1, 32);
	result.data = output;
	result.stride = 2 * sizeof(uint32_t);
	assert(renderer.readScene(result));
	std::array<uint8_t, 8> rgba{};
	for (int i = 0; i < 2; ++i) {
		rgba[i * 4 + 0] = (output[i] >> 16) & 0xff;
		rgba[i * 4 + 1] = (output[i] >> 8) & 0xff;
		rgba[i * 4 + 2] = output[i] & 0xff;
		rgba[i * 4 + 3] = output[i] >> 24;
	}
	return rgba;
}

void testRetainedSceneCopy(gEGLRenderer &renderer)
{
	// testSceneFrameCapture leaves its scene alive, so start from a clean renderer.
	assert(renderer.destroyScene());
	uint32_t pixels[] = {0xff010203, 0xff040506};
	gUnmanagedSurface scene(2, 1, 32);
	scene.data = pixels;
	scene.stride = 2 * sizeof(uint32_t);
	assert(renderer.createScene(scene));
	assert(renderer.resetScene(scene));
	const auto expected = sceneRgba(renderer);

	GLuint copy = 0;
	assert(renderer.captureSceneCopy(copy));
	assert(copy != 0);
	assert(readTextureRgba(copy) == expected);

	// Changing the live scene must leave the retained copy untouched.
	assert(renderer.fillScene(gRegion(eRect(0, 0, 2, 1)), gRGB(0x20, 0x30, 0x40, 0x30)));
	assert(sceneRgba(renderer) != expected);
	assert(readTextureRgba(copy) == expected);

	renderer.releaseSceneCopy(copy);
	assert(copy == 0);
}

void testRetainedRect(gEGLRenderer &renderer)
{
	assert(renderer.destroyScene());
	uint32_t pixels[] = {0xff010203, 0xff040506};
	gUnmanagedSurface scene(2, 1, 32);
	scene.data = pixels;
	scene.stride = 2 * sizeof(uint32_t);
	assert(renderer.createScene(scene));
	assert(renderer.resetScene(scene));
	GLuint copy = 0;
	assert(renderer.captureSceneCopy(copy));
	// The live scene changes, so the draws below can only show the retained copy.
	assert(renderer.fillScene(gRegion(eRect(0, 0, 2, 1)), gRGB(0x20, 0x30, 0x40, 0x30)));

	glDisable(GL_BLEND);
	assert(!renderer.drawRetainedRect(0, 2, 1, eRect(8, 8, 1, 1), eRect(0, 0, 1, 1), 1.0f));
	assert(!renderer.drawRetainedRect(copy, 2, 1, eRect(8, 8, 1, 1), eRect(2, 0, 1, 1), 1.0f));
	assert(!renderer.drawRetainedRect(copy, 2, 1, eRect(8, 8, 0, 1), eRect(0, 0, 1, 1), 1.0f));
	assert(renderer.drawRetainedRect(copy, 2, 1, eRect(8, 8, 1, 1), eRect(1, 0, 1, 1), 1.0f));
	checkPixel(8, 8, 0x04, 0x05, 0x06, 0xff);
	assert(renderer.drawRetainedRect(copy, 2, 1, eRect(8, 9, 2, 1), eRect(0, 0, 2, 1), 1.0f));
	checkPixel(8, 9, 0x01, 0x02, 0x03, 0xff);
	checkPixel(9, 9, 0x04, 0x05, 0x06, 0xff);

	renderer.releaseSceneCopy(copy);
	assert(copy == 0);
	assert(renderer.destroyScene());
}

void checkNear(int x, int y, int red, int green, int blue, int tolerance)
{
	uint8_t pixel[4] = {};
	glReadPixels(x, 15 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	assert(glGetError() == GL_NO_ERROR);
	auto near = [tolerance](int actual, int expected) {
		return actual - expected <= tolerance && expected - actual <= tolerance;
	};
	const bool matches = near(pixel[0], red) && near(pixel[1], green) && near(pixel[2], blue);
	if (!matches)
		eWarning("[test] pixel %d,%d is %d,%d,%d instead of %d,%d,%d", x, y,
			pixel[0], pixel[1], pixel[2], red, green, blue);
	assert(matches);
}

void testRoundedRect(gEGLRenderer &renderer)
{
	assert(renderer.destroyScene());
	GLboolean blendEnabled = glIsEnabled(GL_BLEND);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	gRGB color(255, 255, 255, 0);
	std::vector<gRGB> tooMany(17, color);
	assert(!renderer.drawRoundedRect(eRect(8, 8, 0, 4), 0.0f, &color, 1, true));
	assert(!renderer.drawRoundedRect(eRect(8, 8, 4, 4), 0.0f, nullptr, 1, true));
	assert(!renderer.drawRoundedRect(eRect(8, 8, 4, 4), 0.0f, &color, 0, true));
	assert(!renderer.drawRoundedRect(eRect(8, 8, 4, 4), 0.0f, tooMany.data(), 17, true));
	assert(!renderer.drawRoundedRect(eRect(8, 8, 4, 4), -1.0f, &color, 1, true));

	// Match the software gradient at each pixel, including odd lengths and equal final stops.
	const std::vector<std::vector<gRGB>> gradients = {
		{gRGB(255, 0, 0), gRGB(0, 0, 255)},
		{gRGB(255, 0, 0), gRGB(0, 255, 0), gRGB(0, 0, 255)},
		{gRGB(255, 0, 0), gRGB(0, 0, 255), gRGB(0, 0, 255)}
	};
	for (const auto &gradient : gradients) {
		for (int length : {4, 5}) {
			uint32_t *expected = gradient.size() == 2 || gradient[1] == gradient[2]
				? createGradientBuffer2(length, gradient[0], gradient[1])
				: createGradientBuffer3(length, gradient);
			assert(expected);
			for (bool vertical : {false, true}) {
				const eRect rect(8, 8, vertical ? 2 : length, vertical ? length : 2);
				assert(renderer.drawRoundedRect(rect, 0.0f, gradient.data(), static_cast<int>(gradient.size()), vertical));
				for (int i = 0; i < length; ++i) {
					const uint32_t value = expected[i];
					checkNear(vertical ? 8 : 8 + i, vertical ? 8 + i : 8,
						(value >> 16) & 0xff, (value >> 8) & 0xff, value & 0xff, 2);
				}
			}
			std::free(expected);
		}
	}

	// A radius of 2 rounds the corner: the interior stays solid, the corner is partly covered.
	glClear(GL_COLOR_BUFFER_BIT);
	gRGB solid(0, 255, 0, 0);
	assert(renderer.drawRoundedRect(eRect(8, 8, 4, 4), 2.0f, &solid, 1, true));
	checkPixel(10, 10, 0, 255, 0, 255);
	uint8_t corner[4] = {};
	glReadPixels(8, 15 - 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, corner);
	assert(glGetError() == GL_NO_ERROR);
	assert(corner[3] > 0 && corner[3] < 255);

	// Only the configured top-left corner is rounded.
	glClear(GL_COLOR_BUFFER_BIT);
	assert(renderer.drawRoundedRect(eRect(8, 8, 4, 4), 2.0f, &solid, 1, true, 1));
	glReadPixels(8, 15 - 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, corner);
	assert(glGetError() == GL_NO_ERROR && corner[3] > 0 && corner[3] < 255);
	checkPixel(11, 8, 0, 255, 0, 255);
	checkPixel(8, 11, 0, 255, 0, 255);
	checkPixel(11, 11, 0, 255, 0, 255);

	if (!blendEnabled)
		glDisable(GL_BLEND);
}

void testSelectionBar(gEGLRenderer &renderer)
{
	assert(renderer.destroyScene());
	GLboolean blendEnabled = glIsEnabled(GL_BLEND);

	// Rows of the after scene are 0xff010203 and of the before scene 0xff040506.
	std::array<uint32_t, 16> afterPixels;
	afterPixels.fill(0xff010203);
	afterPixels[13] = 0xffaabbcc;
	std::array<uint32_t, 16> beforePixels;
	beforePixels.fill(0xff040506);
	beforePixels[1] = 0xff112233;
	gUnmanagedSurface scene(4, 4, 32);
	scene.stride = 4 * sizeof(uint32_t);
	scene.data = afterPixels.data();
	assert(renderer.createScene(scene));
	assert(renderer.resetScene(scene));
	GLuint after = 0;
	assert(renderer.captureSceneCopy(after));
	scene.data = beforePixels.data();
	assert(renderer.resetScene(scene));
	GLuint before = 0;
	assert(renderer.captureSceneCopy(before));
	std::array<uint32_t, 16> targetBeforePixels;
	targetBeforePixels.fill(0xff102030);
	scene.data = targetBeforePixels.data();
	assert(renderer.resetScene(scene));
	GLuint targetBefore = 0;
	assert(renderer.captureSceneCopy(targetBefore));
	assert(renderer.destroyScene());

	gSelectionBarStyle style;
	style.colors.push_back(gRGB(255, 0, 0, 0));
	gSelectionBarStyle empty;
	const gRegion uncovered;
	const eRect top(0, 0, 4, 1), bottom(0, 3, 4, 1);

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	assert(!composeSelectionBar(renderer, style, 0, after, 4, 4, top, bottom, top, uncovered));
	assert(!composeSelectionBar(renderer, empty, before, after, 4, 4, top, bottom, top, uncovered));
	assert(!composeSelectionBar(renderer, style, before, after, 4, 4, top, bottom, eRect(), uncovered));

	// A fresh back buffer needs the scene outside the moving rows too.
	assert(composeSelectionBar(renderer, style, before, after, 4, 4,
		eRect(1, 1, 2, 1), eRect(1, 2, 2, 1), eRect(1, 1, 2, 1), uncovered));
	checkPixel(0, 0, 0x01, 0x02, 0x03, 0xff);

	// Halfway the bar sits on row 1; the area it left shows the after scene, and the
	// destination row is the before scene until the bar reaches it.
	assert(composeSelectionBar(renderer, style, before, after, 4, 4, top, bottom, eRect(0, 1, 4, 1), uncovered));
	checkPixel(0, 0, 0x01, 0x02, 0x03, 0xff);
	checkPixel(3, 1, 255, 0, 0, 0xff);
	checkPixel(0, 2, 0x01, 0x02, 0x03, 0xff);
	checkPixel(0, 3, 0x04, 0x05, 0x06, 0xff);

	// A retarget uses the latest unselected destination, not the original snapshot.
	assert(composeSelectionBar(renderer, style, before, after, 4, 4, top, bottom,
		eRect(0, 1, 4, 1), uncovered, targetBefore));
	checkPixel(0, 3, 0x10, 0x20, 0x30, 0xff);

	// Content in the selected rows stays above the moving bar.
	glClear(GL_COLOR_BUFFER_BIT);
	assert(composeSelectionBar(renderer, style, before, after, 4, 4, top, bottom, top, uncovered));
	checkPixel(1, 0, 0x11, 0x22, 0x33, 0xff);

	glClear(GL_COLOR_BUFFER_BIT);
	assert(composeSelectionBar(renderer, style, before, after, 4, 4, top, bottom, bottom, uncovered));
	checkPixel(0, 0, 0x01, 0x02, 0x03, 0xff);
	checkPixel(0, 2, 0x01, 0x02, 0x03, 0xff);
	checkPixel(1, 3, 0xaa, 0xbb, 0xcc, 0xff);

	// A foreground popup must remain above the bar and destination row.
	glClear(GL_COLOR_BUFFER_BIT);
	assert(composeSelectionBar(renderer, style, before, after, 4, 4, top, bottom, eRect(0, 1, 4, 1),
		gRegion(eRect(1, 1, 1, 3))));
	checkPixel(1, 1, 0x01, 0x02, 0x03, 0xff);
	checkPixel(1, 3, 0xaa, 0xbb, 0xcc, 0xff);

	// Selected-row copies respect both the moving bar and row outlines.
	style.radius = 1.0f;
	glClear(GL_COLOR_BUFFER_BIT);
	assert(composeSelectionBar(renderer, style, before, after, 4, 4,
		eRect(0, 0, 4, 2), eRect(0, 2, 4, 2), eRect(0, 1, 4, 2), uncovered));
	checkPixel(1, 1, 0x04, 0x05, 0x06, 0xff);
	uint8_t rounded[4] = {};
	glReadPixels(0, 15 - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rounded);
	assert(glGetError() == GL_NO_ERROR && rounded[0] > 4 && rounded[0] < 255);
	style.edges = 1;
	glClear(GL_COLOR_BUFFER_BIT);
	assert(composeSelectionBar(renderer, style, before, after, 4, 4,
		eRect(0, 0, 4, 2), eRect(0, 2, 4, 2), eRect(0, 1, 4, 2), uncovered));
	checkPixel(3, 1, 0x04, 0x05, 0x06, 0xff);

	renderer.releaseSceneCopy(before);
	renderer.releaseSceneCopy(after);
	renderer.releaseSceneCopy(targetBefore);
	assert(before == 0 && after == 0 && targetBefore == 0);
	if (blendEnabled)
		glEnable(GL_BLEND);
	else
		glDisable(GL_BLEND);
}

void testSelectionPixmapBar(gEGLRenderer &renderer)
{
	assert(renderer.destroyScene());
	const GLboolean blendEnabled = glIsEnabled(GL_BLEND);
	const uint32_t base = 0xff202020, plain = 0xff050505, text = 0xffffffff, icon = 0xff00ff00;
	const eRect from(0, 0, 4, 2), to(0, 2, 4, 2), halfway(0, 1, 4, 2);
	const gRegion uncovered;

	for (bool blend : {false, true}) {
		// A red line above a blue one, with a translucent and a transparent column.
		ePtr<gPixmap> pixmap = new gPixmap(eSize(4, 2), 32, gPixmap::accelNever);
		uint32_t *bar = static_cast<uint32_t *>(pixmap->surface->data);
		const int stride = pixmap->surface->stride / 4;
		const uint32_t lines[2] = {0xffff0000, 0xff0000ff};
		uint32_t rest[2][4];
		for (int y = 0; y < 2; ++y)
			for (int x = 0; x < 4; ++x) {
				uint32_t pixel = lines[y];
				if (x == 0)
					pixel = (pixel & 0xffffff) | 0x80000000;
				else if (x == 3)
					pixel = 0;
				bar[y * stride + x] = pixel;
				gRGB blended(base);
				blended.alpha_blend(gRGB(pixel));
				rest[y][x] = blend ? blended.value : (pixel ? pixel : base);
			}
		std::array<uint32_t, 16> beforePixels, afterPixels;
		beforePixels.fill(plain);
		afterPixels.fill(plain);
		for (int y = 0; y < 2; ++y)
			for (int x = 0; x < 4; ++x) {
				beforePixels[y * 4 + x] = rest[y][x];
				afterPixels[(y + 2) * 4 + x] = rest[y][x];
			}
		beforePixels[1 * 4 + 1] = text;
		afterPixels[2 * 4 + 2] = icon;

		gUnmanagedSurface scene(4, 4, 32);
		scene.stride = 4 * sizeof(uint32_t);
		scene.data = beforePixels.data();
		assert(renderer.createScene(scene));
		assert(renderer.resetScene(scene));
		GLuint before = 0, after = 0;
		assert(renderer.captureSceneCopy(before));
		scene.data = afterPixels.data();
		assert(renderer.resetScene(scene));
		assert(renderer.captureSceneCopy(after));
		assert(renderer.destroyScene());
		GLuint texture = renderer.uploadPixmapTexture(*pixmap->surface);
		assert(texture);

		gSelectionBarStyle style;
		style.pixmap = pixmap;
		style.pixmapRect = eRect(0, 0, 4, 2);
		style.pixmapBlend = blend;
		assert(!composeSelectionBar(renderer, style, before, after, 4, 4, from, to, halfway, uncovered));
		gSelectionBarTextures textures;
		textures.pixmap = texture;

		const auto checkColor = [](int x, int y, uint32_t color) {
			checkNear(x, y, (color >> 16) & 0xff, (color >> 8) & 0xff, color & 0xff, 2);
		};
		for (bool filled : {true, false}) {
			style.colors.clear();
			if (filled)
				style.colors.push_back(gRGB(0x20, 0x20, 0x20));
			assert(composeSelectionBar(renderer, style, before, after, 4, 4, from, to, halfway, uncovered, 0, textures));
			// The pixmap moved by one line; neither row keeps its own copy of it.
			checkColor(2, 1, lines[0]);
			checkColor(1, 2, lines[1]);
			// Text and icons of both rows stay above it.
			checkColor(1, 1, text);
			checkColor(2, 2, icon);
			// The bar has left the first line and not reached the last one.
			checkColor(1, 0, plain);
			checkColor(1, 3, plain);
			// Transparent pixels show the row fill.
			checkColor(3, 1, base);
			checkColor(3, 2, base);
			if (filled && blend) {
				checkColor(0, 1, rest[0][0]);
				checkColor(0, 2, rest[1][0]);
			}
		}
		// At rest the frame equals the finished scene.
		style.colors.assign(1, gRGB(0x20, 0x20, 0x20));
		assert(composeSelectionBar(renderer, style, before, after, 4, 4, from, to, to, uncovered, 0, textures));
		for (int y = 0; y < 4; ++y)
			for (int x = 0; x < 4; ++x)
				checkColor(x, y, afterPixels[y * 4 + x]);

		renderer.releaseSceneCopy(texture);
		renderer.releaseSceneCopy(before);
		renderer.releaseSceneCopy(after);
	}
	if (blendEnabled)
		glEnable(GL_BLEND);
	else
		glDisable(GL_BLEND);
}

// Compares whole frames with the software result: bar, then content, then the window.
void testSelectionBehindWindow(gEGLRenderer &renderer)
{
	assert(renderer.destroyScene());
	const GLboolean blendEnabled = glIsEnabled(GL_BLEND);
	constexpr int width = 4, height = 8, rowHeight = 4;
	const eRect from(0, 0, width, rowHeight), to(0, rowHeight, width, rowHeight);
	const eRect windowRect(1, 1, 2, 6);
	const gRegion uncovered;
	// Translucent, with one opaque and one transparent pixel.
	std::array<uint32_t, 2 * 6> windowPixels;
	windowPixels.fill(0x80406080);
	windowPixels[2 * 2] = 0xffc0a020;
	windowPixels[3 * 2 + 1] = 0x00ffffff;

	enum { solid, gradient, pixmap };
	for (int look : {solid, gradient, pixmap}) {
		gSelectionBarStyle style;
		std::array<uint32_t, rowHeight> lines;
		lines.fill(0xffc03010);
		if (look == gradient) {
			style.colors = {gRGB(255, 0, 0), gRGB(0, 255, 0), gRGB(0, 0, 255)};
			uint32_t *buffer = createGradientBuffer3(rowHeight, style.colors);
			assert(buffer);
			std::copy_n(buffer, rowHeight, lines.begin());
			std::free(buffer);
		} else if (look == solid)
			style.colors.push_back(gRGB(0xc0, 0x30, 0x10));
		else {
			style.colors.push_back(gRGB(0x20, 0x20, 0x20));
			style.pixmap = new gPixmap(eSize(width, rowHeight), 32, gPixmap::accelNever);
			style.pixmapRect = eRect(0, 0, width, rowHeight);
			lines = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00};
			for (int y = 0; y < rowHeight; ++y)
				std::fill_n(reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(style.pixmap->surface->data) +
					y * style.pixmap->surface->stride), width, lines[y]);
		}

		for (bool behind : {false, true}) {
			const auto expected = [&](const eRect &bar, int x, int y) {
				uint32_t color = bar.contains(x, y) ? lines[y - bar.top()] : 0xff050505;
				if (bar.contains(x, y) && ((x == 1 && y == 3) || (x == 2 && y == 4) || (x == 0 && y == 5)))
					color = 0xffffffff; // text of both rows
				gRGB pixel(color);
				if (behind && windowRect.contains(x, y))
					pixel.alpha_blend(gRGB(windowPixels[(y - windowRect.top()) * windowRect.width() + x - windowRect.left()]));
				return pixel;
			};
			const auto capture = [&](const eRect &bar) {
				std::array<uint32_t, width * height> pixels;
				for (int y = 0; y < height; ++y)
					for (int x = 0; x < width; ++x)
						pixels[y * width + x] = expected(bar, x, y).value;
				gUnmanagedSurface scene(width, height, 32);
				scene.data = pixels.data();
				assert(renderer.createScene(scene) && renderer.resetScene(scene));
				GLuint texture = 0;
				assert(renderer.captureSceneCopy(texture) && renderer.destroyScene());
				return texture;
			};
			GLuint before = capture(from), after = capture(to);
			gSelectionBarTextures textures;
			if (style.pixmap) {
				textures.pixmap = renderer.uploadPixmapTexture(*style.pixmap->surface);
				assert(textures.pixmap);
			}
			textures.gradient = uploadSelectionGradient(renderer, style, from.size());
			assert((textures.gradient != 0) == (look == gradient));
			if (behind) {
				gUnmanagedSurface window(windowRect.width(), windowRect.height(), 32);
				window.data = windowPixels.data();
				textures.window = renderer.uploadPixmapTexture(window);
				assert(textures.window);
				textures.windowRect = windowRect;
			}
			for (int top = 0; top <= rowHeight; ++top) {
				const eRect moving(0, top, width, rowHeight);
				assert(composeSelectionBar(renderer, style, before, after, width, height, from, to, moving,
					uncovered, 0, textures));
				for (int y = 0; y < height; ++y)
					for (int x = 0; x < width; ++x) {
						const gRGB color = expected(moving, x, y);
						checkNear(x, y, color.r, color.g, color.b, 3);
					}
			}
			renderer.releaseSceneCopy(before);
			renderer.releaseSceneCopy(after);
			renderer.releaseSceneCopy(textures.pixmap);
			renderer.releaseSceneCopy(textures.gradient);
			renderer.releaseSceneCopy(textures.window);
		}
	}

	gSelectionBarStyle translucent;
	translucent.colors = {gRGB(255, 0, 0, 1), gRGB(0, 0, 255)};
	assert(!uploadSelectionGradient(renderer, translucent, from.size()));
	if (blendEnabled)
		glEnable(GL_BLEND);
	else
		glDisable(GL_BLEND);
}

void testWindowEffect(gEGLRenderer &renderer)
{
	assert(renderer.destroyScene());
	GLboolean blendEnabled = glIsEnabled(GL_BLEND);

	// Every pixel of the retained scene is 0xff010203.
	std::array<uint32_t, 16> pixels;
	pixels.fill(0xff010203);
	gUnmanagedSurface scene(4, 4, 32);
	scene.stride = 4 * sizeof(uint32_t);
	scene.data = pixels.data();
	assert(renderer.createScene(scene));
	assert(renderer.resetScene(scene));
	GLuint copy = 0;
	assert(renderer.captureSceneCopy(copy));
	assert(renderer.destroyScene());

	// Preset 2 scales around the centre: 0.86 at progress 0, identity at progress 1.
	gWindowEffectRect rect;
	assert(windowEffectRect(eRect(0, 0, 4, 4), 1.0f, 4, 4, 2, rect));
	assert(rect.dest == eRect(0, 0, 4, 4) && rect.alpha == 1.0f);
	assert(windowEffectRect(eRect(0, 0, 4, 4), 0.0f, 4, 4, 2, rect));
	assert(rect.dest == eRect(0, 0, 3, 3) && rect.alpha == 0.0f);
	assert(!windowEffectRect(eRect(0, 0, 4, 4), NAN, 4, 4, 2, rect));
	assert(!windowEffectRect(eRect(0, 0, 4, 4), 1.0f, 4, 4, gWindowAnimationPresetCount, rect));
	assert(!windowEffectRect(eRect(0, 0, 0, 0), 1.0f, 4, 4, 2, rect));

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	assert(!composeWindowEffect(renderer, 0, 4, 4, eRect(0, 0, 4, 4), 1.0f, 2));
	assert(!composeWindowEffect(renderer, copy, 4, 4, eRect(2, 2, 4, 4), 1.0f, 2));

	// At full progress the window covers the screen; at half progress its destination
	// is smaller, so the bottom-right pixel keeps the opaque background.
	assert(composeWindowEffect(renderer, copy, 4, 4, eRect(0, 0, 4, 4), 1.0f, 2));
	checkPixel(0, 0, 0x01, 0x02, 0x03, 0xff);
	checkPixel(3, 3, 0x01, 0x02, 0x03, 0xff);

	glClear(GL_COLOR_BUFFER_BIT);
	assert(composeWindowEffect(renderer, copy, 4, 4, eRect(0, 0, 4, 4), 0.5f, 2));
	checkPixel(3, 3, 0, 0, 0, 0xff);

	renderer.releaseSceneCopy(copy);
	assert(copy == 0);
	if (blendEnabled)
		glEnable(GL_BLEND);
	else
		glDisable(GL_BLEND);
}

// Reads any texture size, in the same RGBA layout as readBoundFramebuffer.
static std::vector<uint8_t> readTextureSized(GLuint texture, int width, int height)
{
	GLint previous = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
	GLuint framebuffer = 0;
	glGenFramebuffers(1, &framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
	std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	assert(glGetError() == GL_NO_ERROR);
	glBindFramebuffer(GL_FRAMEBUFFER, previous);
	glDeleteFramebuffers(1, &framebuffer);
	return pixels;
}

void testSelectionMotion()
{
	setAnimation_current(0);
	setAnimation_current_listbox(0);
	assert(!gSelectionMotion::enabled());
	setAnimation_current_listbox(2);
	assert(!gSelectionMotion::enabled());
	setAnimation_current(1);
	assert(gSelectionMotion::enabled());
	setAnimation_current(0);
	assert(!gSelectionMotion::enabled());
	setAnimation_current_listbox(1);
	assert(gSelectionMotion::enabled());
	setAnimation_current_listbox(0);
	assert(!gSelectionMotion::enabled());
	setAnimation_speed(20);
	assert(gSelectionMotion::rowDurationMs() == 140);
	setAnimation_speed(15);
	assert(gSelectionMotion::rowDurationMs() == 105);
	assert(gSelectionMotion::durationMs(40, 40) == 105);
	assert(gSelectionMotion::durationMs(400, 40) == 150);
	assert(gSelectionMotion::durationMs(1, 40) == 60);

	// A single key press glides one row at the distance-scaled speed.
	gSelectionMotionSpec glide;
	glide.from = eRect(0, 0, 100, 40);
	glide.to = eRect(0, 40, 100, 40);
	gSelectionMotion motion;
	motion.start(glide, 1000);
	assert(motion.moving().y() == 0 && !motion.reached());
	unsigned long long now = 1000;
	int frames = 0;
	while (!motion.reached() && frames < 10) {
		now += 16000;
		motion.advance(now);
		++frames;
	}
	assert(motion.reached() && frames < 10);
	assert(motion.moving().x() == 0 && motion.moving().y() == 40);

	// A repeat that is more than two rows behind snaps to the target.
	gSelectionMotionSpec repeat = glide;
	repeat.to = eRect(0, 200, 100, 40);
	repeat.key_presses = 5;
	gSelectionMotion snapped;
	snapped.start(repeat, 1000);
	assert(snapped.moving().y() == 200);
	assert(snapped.advance(1000).reached);

	// A retarget while moving keeps the bar on its way, and it still reaches the new row.
	gSelectionMotion retargeted;
	retargeted.start(glide, 1000);
	retargeted.advance(1016000);
	assert(!retargeted.reached() && retargeted.moving().y() > 0 && retargeted.moving().y() < 40);
	gSelectionMotionSpec next = glide;
	next.from = eRect(0, 40, 100, 40);
	next.to = eRect(0, 80, 100, 40);
	next.key_presses = 1;
	next.press_us = 2000000;
	next.previous_press_us = 1950000;
	retargeted.retarget(next, 1032000);
	assert(retargeted.velocity() > 0.0f);
	const int retargetPosition = retargeted.moving().y();
	retargeted.advance(1032000);
	assert(!retargeted.reached() && retargeted.moving().y() == retargetPosition);
	for (int i = 0; i < 30 && !retargeted.reached(); ++i)
		retargeted.advance(1032000 + 16000ULL * (i + 1));
	assert(retargeted.reached() && retargeted.moving().y() == 80);

	// A fast repeat must not apply its new velocity to time before the retarget.
	gSelectionMotion fastRetarget;
	fastRetarget.start(glide, 1000);
	fastRetarget.advance(17000);
	const int previousPosition = fastRetarget.moving().y();
	next.press_us = 25000;
	next.previous_press_us = 23000;
	fastRetarget.retarget(next, 25000);
	fastRetarget.advance(25000);
	assert(!fastRetarget.reached() && fastRetarget.moving().y() == previousPosition);
}

void testSelectionGesture()
{
	gSelectionMotionSpec first;
	first.from = eRect(0, 0, 100, 40);
	first.to = eRect(0, 40, 100, 40);
	gSelectionMotionSpec second = first;
	second.to = eRect(0, 80, 100, 40);

	// Only the newest queued spec runs, and it runs once.
	gSelectionGesture gesture;
	gesture.queue(first, 1);
	gesture.queue(second, 1);
	assert(gesture.hasPending() && gesture.pendingBounds() == (first.from | second.to));
	gSelectionMotionSpec taken;
	unsigned long long source = 0;
	assert(gesture.takePending(taken, source));
	assert(taken.to.y() == 80 && source == 1);
	assert(!gesture.takePending(taken, source));

	// A cancel from another list keeps the pending spec; source 0 cancels any list.
	gesture.queue(first, 2);
	gesture.dropPending(1);
	assert(gesture.hasPending());
	gesture.dropPending(2);
	assert(!gesture.hasPending());
	gesture.queue(first, 3);
	gesture.dropPending(0);
	assert(!gesture.hasPending());

	// A window drawing over the list drops the gesture for the rest of the cycle.
	gesture.queue(first, 1);
	gesture.markRepaint();
	gesture.interruptCycle();
	assert(!gesture.hasPending() && gesture.interrupted() && gesture.repaintPending());
	gesture.endCycle();
	assert(!gesture.interrupted() && !gesture.repaintPending());

	// The complete pre-paint scene is captured once per cycle.
	assert(gesture.needsBeforeCapture());
	assert(!gesture.needsBeforeCapture());
	gesture.endCycle();
	assert(gesture.needsBeforeCapture());
	gesture.setBefore(7);
	assert(gesture.beforeReady());
	gesture.endCycle();
	assert(!gesture.needsBeforeCapture());
	assert(gesture.takeBefore() == 7 && !gesture.beforeReady());

	// The surface behind the bar is restored once per cycle, and only when damage exists.
	gesture.beginDamage(eRect(0, 0, 200, 200), eRect(0, 40, 100, 40));
	gesture.addDamage(eRect(0, 80, 100, 40));
	gesture.takeErase(5);
	gesture.endCycle();
	gesture.beginDamage(eRect(0, 0, 200, 200), eRect(0, 40, 100, 40));
	gSelectionGesture::BarRestore restore = gesture.takeErase(5);
	assert(restore.texture == 5 && restore.damage == eRect(0, 40, 100, 40));
	assert(gesture.takeErase(5).texture == 0);
	gesture.endCycle();
	assert(gesture.takeErase(0).texture == 0);
	assert(gSelectionGesture::boundsFor(eRect(), eRect(0, 0, 1, 1), eRect(0, 0, 1920, 1080)) == eRect(0, 0, 1920, 1080));
}

void testCompactWindowEffect(gEGLRenderer &renderer)
{
	assert(renderer.destroyScene());
	GLboolean blendEnabled = glIsEnabled(GL_BLEND);

	// Pixel i of the 4x4 scene is (i + 1) in every colour channel, so each copied pixel
	// identifies its source position.
	std::array<uint32_t, 16> pixels;
	for (int i = 0; i < 16; ++i)
		pixels[i] = 0xff000000 | ((i + 1) * 0x010101);
	gUnmanagedSurface scene(4, 4, 32);
	scene.stride = 4 * sizeof(uint32_t);
	scene.data = pixels.data();
	assert(renderer.createScene(scene));
	assert(renderer.resetScene(scene));

	GLuint whole = 0;
	assert(renderer.captureSceneCopy(whole));
	const auto wholeRgba = readTextureSized(whole, 4, 4);

	// The window is the 2x2 rectangle at (1,1). Its texture must equal that block of the
	// full copy, which fixes the row order of the partial capture.
	std::vector<uint8_t> expected;
	for (int row = 1; row < 3; ++row)
		for (int column = 1; column < 3; ++column)
			for (int channel = 0; channel < 4; ++channel)
				expected.push_back(wholeRgba[(row * 4 + column) * 4 + channel]);

	GLuint window = 0;
	assert(!captureCompactWindow(renderer, eRect(1, 1, 2, 2), 2, window));
	assert(window == 0);
	assert(!captureCompactWindow(renderer, eRect(3, 3, 2, 2), 17, window));
	assert(window == 0);
	assert(captureCompactWindow(renderer, eRect(1, 1, 2, 2), 17, window));
	assert(window != 0);
	assert(readTextureSized(window, 2, 2) == expected);

	assert(renderer.destroyScene());
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	assert(!composeCompactWindowEffect(renderer, 0, eRect(1, 1, 2, 2), 1.0f, 4, 4, 17));
	assert(!composeCompactWindowEffect(renderer, window, eRect(1, 1, 2, 2), 1.0f, 4, 4, 2));

	// Preset 17 only fades, so at progress 0 the window is invisible and at progress 1 its
	// pixels cover the captured rectangle exactly.
	assert(composeCompactWindowEffect(renderer, window, eRect(1, 1, 2, 2), 0.0f, 4, 4, 17));
	checkPixel(1, 1, 0, 0, 0, 0xff);
	glClear(GL_COLOR_BUFFER_BIT);
	assert(composeCompactWindowEffect(renderer, window, eRect(1, 1, 2, 2), 1.0f, 4, 4, 17));
	for (int row = 0; row < 2; ++row)
		for (int column = 0; column < 2; ++column) {
			const size_t offset = static_cast<size_t>(row * 2 + column) * 4;
			checkPixel(1 + column, 1 + row, expected[offset], expected[offset + 1], expected[offset + 2],
				expected[offset + 3]);
		}
	checkPixel(0, 0, 0, 0, 0, 0xff);
	checkPixel(3, 3, 0, 0, 0, 0xff);

	renderer.releaseSceneCopy(window);
	renderer.releaseSceneCopy(whole);
	assert(window == 0 && whole == 0);
	if (blendEnabled)
		glEnable(GL_BLEND);
	else
		glDisable(GL_BLEND);
}

void testGlyphLut(gEGLRenderer &renderer)
{
	// Same coverage rule as eTextPara::blit: level = byte >> 4, level 0 draws nothing.
	uint32_t lut[16];
	for (int i = 0; i < 16; ++i)
		lut[i] = 0xff000000 | (i * 0x010101);
	uint32_t pixels[] = {0xff010203, 0xff010203, 0xff010203};
	gUnmanagedSurface scene(3, 1, 32);
	scene.data = pixels;
	scene.stride = 3 * sizeof(uint32_t);
	assert(renderer.createScene(scene));
	assert(renderer.resetScene(scene));

	uint8_t coverage[] = {0x00, 0x5f, 0xf0};
	gUnmanagedSurface glyph(3, 1, 8);
	glyph.data = coverage;
	glyph.stride = 3;
	uint32_t output[3] = {};
	gUnmanagedSurface result(3, 1, 32);
	result.data = output;
	result.stride = 3 * sizeof(uint32_t);

	// The clip limits the draw to the middle pixel.
	const gEGLTrafficSnapshot beforeGlyph = snapshotEGLTraffic(eglTrafficStats());
	assert(renderer.drawGlyph(glyph, 0, 0, lut, gRegion(eRect(1, 0, 1, 1))));
	const gEGLTrafficSnapshot afterGlyph = snapshotEGLTraffic(eglTrafficStats());
	if (eglTrafficStatsEnabled()) {
		assert(afterGlyph.atlasUpload.ops == beforeGlyph.atlasUpload.ops + 1);
		assert(afterGlyph.atlasUpload.units > beforeGlyph.atlasUpload.units);
		assert(afterGlyph.glyphDraw.ops == beforeGlyph.glyphDraw.ops + 1);
		assert(afterGlyph.glyphDraw.units == beforeGlyph.glyphDraw.units + 3);
	}
	assert(renderer.readScene(result));
	assert(output[0] == 0xff010203 && output[1] == lut[5] && output[2] == 0xff010203);

	assert(renderer.drawGlyph(glyph, 0, 0, lut, gRegion(eRect(0, 0, 3, 1))));
	if (eglTrafficStatsEnabled())
		assert(snapshotEGLTraffic(eglTrafficStats()).atlasUpload.ops == afterGlyph.atlasUpload.ops);
	assert(renderer.readScene(result));
	assert(output[0] == 0xff010203 && output[1] == lut[5] && output[2] == lut[15]);

	assert(!renderer.drawGlyph(glyph, 0, 0, nullptr, gRegion(eRect(0, 0, 3, 1))));
	gUnmanagedSurface wrongDepth(3, 1, 32);
	wrongDepth.data = pixels;
	wrongDepth.stride = scene.stride;
	assert(!renderer.drawGlyph(wrongDepth, 0, 0, lut, gRegion(eRect(0, 0, 3, 1))));
	assert(renderer.destroyScene());
}

void testRetainedScene(gEGLRenderer &renderer)
{
	uint32_t sourcePixels[8] = {
		0xff010203, 0x80112233, 0x40445566, 0xdeadbeef,
		0x00778899, 0xffaabbcc, 0x7fabcdef, 0xdeadbeef
	};
	gUnmanagedSurface source(3, 2, 32);
	source.data = sourcePixels;
	source.stride = 4 * sizeof(uint32_t);
	assert(renderer.createScene(source));
	assert(!renderer.createScene(source));

	uint32_t outputPixels[8] = {
		0, 0, 0, 0xcafef00d, 0, 0, 0, 0xcafef00d
	};
	gUnmanagedSurface output(3, 2, 32);
	output.data = outputPixels;
	output.stride = 4 * sizeof(uint32_t);
	assert(renderer.readScene(output));
	for (int index : {0, 1, 2, 4, 5, 6})
		assert(outputPixels[index] == sourcePixels[index]);
	assert(outputPixels[3] == 0xcafef00d && outputPixels[7] == 0xcafef00d);

	const gRegion outside(eRect(2, 1, 2, 1));
	assert(!renderer.fillScene(outside, gRGB(1, 2, 3)));
	glEnable(GL_SCISSOR_TEST);
	glScissor(3, 4, 5, 6);
	glDisable(GL_DITHER);
	glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
	glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
	const gRegion clip = gRegion(eRect(0, 0, 1, 1)) | gRegion(eRect(2, 1, 1, 1));
	assert(renderer.fillScene(clip, gRGB(0x10, 0x20, 0x30, 0x40)));
	assert(glIsEnabled(GL_SCISSOR_TEST) && !glIsEnabled(GL_DITHER));
	GLint box[4] = {};
	GLboolean mask[4] = {};
	GLfloat clear[4] = {};
	glGetIntegerv(GL_SCISSOR_BOX, box);
	glGetBooleanv(GL_COLOR_WRITEMASK, mask);
	glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
	assert(box[0] == 3 && box[1] == 4 && box[2] == 5 && box[3] == 6);
	assert(!mask[0] && mask[1] && !mask[2] && mask[3]);
	assert(clear[0] == 0.25f && clear[1] == 0.5f && clear[2] == 0.75f && clear[3] == 1.0f);
	assert(renderer.readScene(output));
	assert(outputPixels[0] == 0xbf102030 && outputPixels[6] == 0xbf102030);
	for (int index : {1, 2, 4, 5})
		assert(outputPixels[index] == sourcePixels[index]);
	assert(outputPixels[3] == 0xcafef00d && outputPixels[7] == 0xcafef00d);

	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDisable(GL_BLEND);
	assert(renderer.drawScene(8, 8, 3, 2));
	checkPixel(8, 8, 0x10, 0x20, 0x30, 0xbf);
	checkPixel(9, 8, 0x11, 0x22, 0x33, 0x80);
	checkPixel(8, 9, 0x77, 0x88, 0x99, 0x00);
	checkPixel(10, 9, 0x10, 0x20, 0x30, 0xbf);

	sourcePixels[0] = 0x12345678;
	sourcePixels[1] = 0xff000000;
	sourcePixels[5] = 0x90abcdef;
	const gRegion update = gRegion(eRect(0, 0, 1, 1)) | gRegion(eRect(1, 1, 1, 1));
	GLuint sentinel = 0;
	glGenTextures(1, &sentinel);
	glBindTexture(GL_TEXTURE_2D, sentinel);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
	glPixelStorei(GL_PACK_ALIGNMENT, 8);
	assert(!renderer.updateScene(source, outside));
	assert(!renderer.readScene(output, outside));
	assert(renderer.updateScene(source, gRegion()));
	assert(renderer.readScene(output, gRegion()));
	assert(renderer.updateScene(source, update));
	assert(boundTexture() == sentinel);
	GLint alignment = 0;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
	assert(alignment == 8);
	for (uint32_t &pixel : outputPixels)
		pixel = 0xcafef00d;
	assert(renderer.readScene(output, update));
	assert(outputPixels[0] == sourcePixels[0] && outputPixels[5] == sourcePixels[5]);
	for (int index : {1, 2, 3, 4, 6, 7})
		assert(outputPixels[index] == 0xcafef00d);
	const gRegion compactClip = gRegion(eRect(0, 0, 3, 2)) - gRegion(eRect(1, 0, 1, 1));
	for (uint32_t &pixel : outputPixels)
		pixel = 0xcafef00d;
	assert(renderer.readScene(output, compactClip));
	assert(outputPixels[0] == sourcePixels[0] && outputPixels[5] == sourcePixels[5]);
	assert(outputPixels[2] == sourcePixels[2] && outputPixels[4] == sourcePixels[4]);
	assert(outputPixels[6] == 0xbf102030);
	assert(outputPixels[1] == 0xcafef00d && outputPixels[3] == 0xcafef00d && outputPixels[7] == 0xcafef00d);
	glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
	assert(alignment == 8);
	assert(renderer.readScene(output));
	assert(outputPixels[1] == 0x80112233 && outputPixels[6] == 0xbf102030);
	assert(outputPixels[3] == 0xcafef00d && outputPixels[7] == 0xcafef00d);

	uint32_t patchPixels[] = {0x00112233, 0x80445566, 0xff778899, 0x4099aabb};
	gUnmanagedSurface patch(2, 2, 32);
	patch.data = patchPixels;
	assert(!renderer.blitScene(patch, 0, 0, outside));
	glEnable(static_cast<GLenum>(0xffffffff));
	assert(!renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 2, 2))));
	glEnable(GL_BLEND);
	glEnable(GL_SCISSOR_TEST);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_STENCIL_TEST);
	glEnable(GL_CULL_FACE);
	glEnable(GL_SAMPLE_COVERAGE);
	glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
	glScissor(3, 4, 5, 6);
	glViewport(1, 2, 13, 14);
	glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
	const gRegion firstClip(eRect(1, 0, 1, 2));
	assert(renderer.blitScene(patch, 1, 0, firstClip));
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 1, 1, 1))));
	assert(glIsEnabled(GL_BLEND) && glIsEnabled(GL_SCISSOR_TEST) && !glIsEnabled(GL_DITHER));
	assert(glIsEnabled(GL_DEPTH_TEST) && glIsEnabled(GL_STENCIL_TEST) && glIsEnabled(GL_CULL_FACE));
	assert(glIsEnabled(GL_SAMPLE_COVERAGE) && glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE));
	glGetIntegerv(GL_SCISSOR_BOX, box);
	assert(box[0] == 3 && box[1] == 4 && box[2] == 5 && box[3] == 6);
	glGetBooleanv(GL_COLOR_WRITEMASK, mask);
	assert(!mask[0] && mask[1] && !mask[2] && mask[3]);
	assert(renderer.readScene(output));
	assert(outputPixels[0] == sourcePixels[0] && outputPixels[1] == patchPixels[0]);
	assert(outputPixels[2] == 0x40445566 && outputPixels[4] == patchPixels[2]);
	assert(outputPixels[5] == patchPixels[2] && outputPixels[6] == 0xbf102030);
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SAMPLE_COVERAGE);
	glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glViewport(0, 0, 16, 16);
	assert(renderer.drawScene(8, 8, 3, 2));
	checkPixel(9, 8, 0x11, 0x22, 0x33, 0x00);
	const gRegion whole(eRect(0, 0, 3, 2));
	assert(renderer.blitScene(patch, -1, 0, whole));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == patchPixels[1] && outputPixels[4] == patchPixels[3]);
	assert(renderer.blitScene(patch, 2, 1, whole));
	assert(renderer.readScene(output));
	assert(outputPixels[6] == patchPixels[0]);
	assert(renderer.blitScene(patch, 0, -1, whole));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == patchPixels[2] && outputPixels[1] == patchPixels[3]);
	assert(renderer.blitScene(patch, 4, 0, whole));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == patchPixels[2] && outputPixels[6] == patchPixels[0]);
	assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40)));
	patchPixels[0] = 0x00112233;
	patchPixels[1] = 0x01445566;
	patchPixels[2] = 0x7f778899;
	patchPixels[3] = 0xff99aabb;
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 2, 2)), true));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == 0xff203040);
	assert(outputPixels[1] == patchPixels[1] && outputPixels[4] == patchPixels[2]);
	assert(outputPixels[5] == patchPixels[3] && outputPixels[2] == 0xff203040);
	patchPixels[0] = 0x80112233;
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), true));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == patchPixels[0] && outputPixels[1] == patchPixels[1]);
	if (renderer.supportsExactBlend()) {
		glEnable(static_cast<GLenum>(0xffffffff));
		assert(!renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), false, gEGLBlendMode::exact));
		assert(renderer.readScene(output));
		assert(outputPixels[0] == patchPixels[0] && outputPixels[1] == patchPixels[1]);
		for (unsigned int alpha : {0u, 1u, 127u, 128u, 255u}) {
			assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40, 0x30)));
			patchPixels[0] = (alpha << 24) | 0x00ff0080;
			patchPixels[1] = (alpha << 24) | 0x0000ff10;
			glActiveTexture(GL_TEXTURE1);
			glBindTexture(GL_TEXTURE_2D, sentinel);
			const gEGLTrafficSnapshot beforeCopy = snapshotEGLTraffic(eglTrafficStats());
			assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), false, gEGLBlendMode::exact));
			if (eglTrafficStatsEnabled()) {
				const gEGLTrafficSnapshot afterCopy = snapshotEGLTraffic(eglTrafficStats());
				assert(afterCopy.sceneCopy.ops == beforeCopy.sceneCopy.ops + 1);
				assert(afterCopy.sceneCopy.units == beforeCopy.sceneCopy.units + 3 * 2 * 4);
			}
			GLint active = 0, bound = 0;
			glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
			assert(active == GL_TEXTURE1 && static_cast<GLuint>(bound) == sentinel);
			assert(renderer.readScene(output));
			gRGB expected(0xcf203040u);
			expected.alpha_blend(gRGB(patchPixels[0]));
			assert(outputPixels[0] == expected.value);
			assert(outputPixels[1] == 0xcf203040u);
			assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), false, gEGLBlendMode::exact));
			assert(renderer.readScene(output));
			expected.alpha_blend(gRGB(patchPixels[0]));
			assert(outputPixels[0] == expected.value && outputPixels[1] == 0xcf203040u);
			glActiveTexture(GL_TEXTURE0);
		}
		assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40, 0x30)));
		patchPixels[1] = 0x80405060;
		patchPixels[3] = 0xff102030;
		const gRegion edges = gRegion(eRect(0, 0, 1, 1)) | gRegion(eRect(0, 1, 1, 1));
		assert(renderer.blitScene(patch, -1, 0, edges, false, gEGLBlendMode::exact));
		assert(renderer.readScene(output));
		gRGB top(0xcf203040u), bottom(0xcf203040u);
		top.alpha_blend(gRGB(patchPixels[1]));
		bottom.alpha_blend(gRGB(patchPixels[3]));
		assert(outputPixels[0] == top.value && outputPixels[4] == bottom.value);
		assert(outputPixels[1] == 0xcf203040u && outputPixels[5] == 0xcf203040u);
	}
	assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40, 0x30)));
	patchPixels[0] = 0x80ff0080;
	glDisable(GL_BLEND);
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);
	glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_SUBTRACT);
	assert(!renderer.blitScene(patch, 0, 0, whole, true, gEGLBlendMode::standard));
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, sentinel);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, sentinel);
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), false, gEGLBlendMode::standard));
	GLint active = 0, bound = 0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
	assert(active == GL_TEXTURE1 && static_cast<GLuint>(bound) == sentinel);
	glActiveTexture(GL_TEXTURE0);
	assert(boundTexture() == sentinel);
	assert(!glIsEnabled(GL_BLEND));
	GLint blendState = 0;
	glGetIntegerv(GL_BLEND_SRC_RGB, &blendState);
	assert(blendState == GL_ONE);
	glGetIntegerv(GL_BLEND_DST_RGB, &blendState);
	assert(blendState == GL_ZERO);
	glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendState);
	assert(blendState == GL_ZERO);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &blendState);
	assert(blendState == GL_ONE);
	glGetIntegerv(GL_BLEND_EQUATION_RGB, &blendState);
	assert(blendState == GL_FUNC_REVERSE_SUBTRACT);
	glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &blendState);
	assert(blendState == GL_FUNC_SUBTRACT);
	assert(renderer.readScene(output));
	const uint32_t standard = outputPixels[0];
	assert(((standard >> 24) & 0xff) >= 230 && ((standard >> 24) & 0xff) <= 232);
	assert(((standard >> 16) & 0xff) >= 143 && ((standard >> 16) & 0xff) <= 145);
	assert(((standard >> 8) & 0xff) >= 23 && ((standard >> 8) & 0xff) <= 25);
	assert((standard & 0xff) >= 95 && (standard & 0xff) <= 97);
	assert(outputPixels[1] == 0xcf203040u);
	assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40, 0x30)));
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), false, gEGLBlendMode::standard));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == standard);
	patchPixels[0] = 0xff123456;
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), false, gEGLBlendMode::standard));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == 0xff123456u);
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1))));
	assert(boundTexture() == 0);
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1)), true));
	assert(boundTexture() == 0);
	assert(renderer.readScene(output));
	assert(outputPixels[0] == patchPixels[0]);
	patchPixels[0] = 0xff654321;
	assert(renderer.blitScene(patch, 0, 0, gRegion(eRect(0, 0, 1, 1))));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == patchPixels[0]);
	glEnable(GL_BLEND);
	patchPixels[0] = 0x00ffffff;
	assert(renderer.blitScene(patch, 0, 0, whole, false, gEGLBlendMode::standard));
	assert(glIsEnabled(GL_BLEND));
	glDisable(GL_BLEND);
	glBlendEquation(GL_FUNC_ADD);
	glBlendFunc(GL_ONE, GL_ZERO);
	uint8_t indices[] = {0, 1, 99, 2, 3, 99};
	gRGB palette[] = {gRGB(0x10, 0x20, 0x30, 255), gRGB(0x40, 0x50, 0x60, 128),
		gRGB(0x70, 0x80, 0x90, 127), gRGB(0xa0, 0xb0, 0xc0, 0)};
	gUnmanagedSurface indexed(2, 2, 8);
	indexed.data = indices;
	indexed.stride = 3;
	indexed.clut.data = palette;
	indexed.clut.colors = 4;
	indexed.stride = 1;
	assert(!renderer.blitScene(indexed, 0, 0, whole));
	indexed.stride = 3;
	indexed.clut.colors = 257;
	assert(!renderer.blitScene(indexed, 0, 0, whole));
	indexed.clut.colors = 4;
	assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40)));
	assert(renderer.blitScene(indexed, 0, 0, whole, true));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == 0xff203040 && outputPixels[1] == 0xff203040);
	assert(outputPixels[4] == 0x80708090 && outputPixels[5] == 0xffa0b0c0);
	indexed.clut.colors = 2;
	assert(renderer.blitScene(indexed, 0, 0, whole));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == 0x00102030 && outputPixels[1] == 0x7f405060);
	assert(outputPixels[4] == 0xff020202 && outputPixels[5] == 0xff030303);
	indexed.clut.data = nullptr;
	assert(renderer.blitScene(indexed, 0, 0, whole, true));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == 0xff000000 && outputPixels[1] == 0xff010101);
	assert(outputPixels[4] == 0xff020202 && outputPixels[5] == 0xff030303);
	indexed.clut.data = palette;
	indexed.clut.colors = 4;
	assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40)));
	assert(renderer.blitScene(indexed, 0, 0, gRegion(eRect(0, 0, 1, 2)), false, gEGLBlendMode::standard));
	assert(renderer.readScene(output));
	assert(outputPixels[0] == 0xff203040);
	assert(outputPixels[1] == 0xff203040 && outputPixels[5] == 0xff203040);
	assert(((outputPixels[4] >> 16) & 0xff) >= 71 && ((outputPixels[4] >> 16) & 0xff) <= 73);
	assert(((outputPixels[4] >> 8) & 0xff) >= 87 && ((outputPixels[4] >> 8) & 0xff) <= 89);
	assert((outputPixels[4] & 0xff) >= 103 && (outputPixels[4] & 0xff) <= 105);
	if (renderer.supportsExactBlend()) {
		indexed.clut.data = palette;
		indexed.clut.colors = 4;
		assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40, 0x30)));
		assert(renderer.blitScene(indexed, 0, 0, whole, false, gEGLBlendMode::exact));
		assert(renderer.readScene(output));
		for (int i = 0; i < 4; ++i) {
			gRGB expected(0xcf203040u);
			expected.alpha_blend(gRGB(palette[i].argb() ^ 0xff000000u));
			assert(outputPixels[(i / 2) * 4 + i % 2] == expected.value);
		}
		indexed.clut.colors = 1;
		assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40, 0x30)));
		assert(renderer.blitScene(indexed, 0, 0, whole, false, gEGLBlendMode::exact));
		assert(renderer.readScene(output));
		gRGB missing(0xcf203040u);
		missing.alpha_blend(gRGB(0xff010101u));
		assert(outputPixels[1] == missing.value);
		indexed.clut.data = nullptr;
		assert(renderer.fillScene(whole, gRGB(0x20, 0x30, 0x40, 0x30)));
		assert(renderer.blitScene(indexed, 0, 0, whole, false, gEGLBlendMode::exact));
		assert(renderer.readScene(output));
		assert(outputPixels[1] == missing.value);
	}
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glDeleteTextures(1, &sentinel);
	assert(renderer.destroyScene());
	assert(!renderer.readScene(output));
	glEnable(GL_DITHER);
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
	uint32_t scenePixel = 0xff102030;
	gUnmanagedSurface scene(1, 1, 32);
	scene.data = &scenePixel;
	assert(renderer.createScene(scene));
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
	testTrafficIntervals();
	testCompactSceneReadback();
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

	testRetainedScene(renderer);
	testSceneFrameCapture(renderer);
	testRetainedSceneCopy(renderer);
	testRetainedRect(renderer);
	testRoundedRect(renderer);
	testSelectionBar(renderer);
	testSelectionPixmapBar(renderer);
	testSelectionBehindWindow(renderer);
	testSelectionMotion();
	testSelectionGesture();
	testWindowEffect(renderer);
	testCompactWindowEffect(renderer);
	testSceneReset(renderer);
	testGlyphLut(renderer);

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
