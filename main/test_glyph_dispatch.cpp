#include <lib/gdi/font.h>
#include <lib/gdi/grc.h>
#include <lib/gdi/accel.h>
#include <lib/gdi/epng.h>
#include <lib/gdi/pixmapcache.h>
#include <lib/gui/elistbox.h>
#include <lib/actions/action.h>

#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

#ifdef ENABLE_GLES_SHADERS
#include <lib/gdi/egl/gegl_trial_channel.h>
#endif

void testRenderThread(const char *executable);
void testFontAtlas();
#ifdef ENABLE_EGL_NATIVE_TESTS
void testFramebufferFixedInfoFailure(bool duringResize);
void testFramebufferAutoInitialization(const char *mode);
#endif
#ifdef ENABLE_GLES_SHADERS
void testGlesShader();
#endif

namespace
{
constexpr int width = 160;
constexpr int height = 90;

void testRegionClipping()
{
	const gRegion multi = gRegion(eRect(0, 0, 4, 4)) | gRegion(eRect(8, 0, 4, 4));
	const gRegion inputs[] = {
		gRegion(eRect(0, 0, 10, 10)), gRegion(), gRegion::invalidRegion(),
		gRegion(eRect(2, 3, 0, 4)), multi
	};
	const eRect clips[] = {
		eRect(0, 0, 10, 10), eRect(3, 2, 10, 4), eRect(10, 0, 5, 5),
		eRect(20, 20, 3, 3), eRect(2, 3, 0, 4), eRect::invalidRect()
	};
	for (const gRegion &input : inputs)
	{
		for (const eRect &clip : clips)
		{
			const gRegion clipRegion(clip);
			gRegion expected;
			expected.intersect(input, clipRegion);
			const gRegion result = input & clip;
			assert(result == expected && result.extends == expected.extends);
			gRegion inPlace(input);
			inPlace &= clipRegion;
			assert(inPlace == expected && inPlace.extends == expected.extends);
			gRegion reused(eRect(-10, -10, 4, 4));
			reused.intersect(input, clip);
			assert(reused == expected && reused.extends == expected.extends);
			gRegion aliased(input);
			aliased.intersect(aliased, clip);
			assert(aliased == expected && aliased.extends == expected.extends);
		}
	}
	gRegion self(eRect(1, 2, 3, 4));
	const eRect *storage = self.rects.data();
	self &= self;
	assert(self.rects.data() == storage && self.extends == eRect(1, 2, 3, 4));
}

void testSetClip()
{
	gAccel accel;
	gDC dc(new gPixmap(eSize(10, 10), 32, gPixmap::accelNever));
	gOpcode offset = {};
	offset.opcode = gOpcode::setOffset;
	offset.parm.setOffset = new gOpcode::para::psetOffset;
	offset.parm.setOffset->value = ePoint(2, 3);
	offset.parm.setOffset->rel = 0;
	dc.exec(&offset);

	gOpcode clip = {};
	clip.opcode = gOpcode::setClip;
	clip.parm.clip = new gOpcode::para::psetClip;
	clip.parm.clip->region = gRegion(eRect(0, 0, 15, 12));
	dc.exec(&clip);
	assert(dc.getClip() == gRegion(eRect(2, 3, 8, 7)));
	assert(dc.getClip().extends == eRect(2, 3, 8, 7));

	const gRegion input = gRegion(eRect(0, 0, 2, 2)) | gRegion(eRect(5, 3, 2, 2));
	clip.parm.clip = new gOpcode::para::psetClip;
	clip.parm.clip->region = input;
	dc.exec(&clip);
	gRegion expected = input;
	expected.moveBy(ePoint(2, 3));
	assert(dc.getClip() == expected && dc.getClip().extends == expected.extends);
}

class EmptyGridContent : public iListboxContent
{
	DECLARE_REF(EmptyGridContent);
	void cursorHome() override {}
	void cursorEnd() override {}
	int cursorMove(int) override { return 0; }
	int cursorValid() override { return 0; }
	int cursorSet(int) override { return 0; }
	int cursorGet() override { return 0; }
	void cursorSave() override {}
	void cursorRestore() override {}
	void cursorSaveLine(int) override {}
	int cursorRestoreLine() override { return 0; }
	int size() override { return 0; }
	void setSize(const eSize &) override {}
	void paint(gPainter &, eWindowStyle &, const ePoint &, int) override {}
	int getItemHeight() override { return 100; }
	int getItemWidth() override { return 100; }
	uint8_t getOrientation() override { return eListbox::orGrid; }
};

DEFINE_REF(EmptyGridContent);

void testGridJustification()
{
	ePtr<eActionMap> actions;
	if (eActionMap::getInstance(actions) != 0)
		actions = new eActionMap;
	ePtr<EmptyGridContent> content = new EmptyGridContent;
	eListbox grid(nullptr);
	grid.setOrientation(eListbox::orGrid);
	grid.setItemWidth(100);
	grid.setItemHeight(100);
	grid.setItemAlignment(eListbox::itemAlignJustifyFull);
	grid.setContent(content);

	grid.resize(eSize(150, 150));
	assert(grid.getItemsPerPage() == 1);
	grid.resize(eSize(150, 250));
	assert(grid.getItemsPerPage() == 2);
	grid.resize(eSize(250, 150));
	assert(grid.getItemsPerPage() == 2);
	grid.resize(eSize(250, 250));
	assert(grid.getItemsPerPage() == 4);
}

void testSvgCache()
{
	gAccel accel;
	char filename[] = "/tmp/enigma2-svg-cache-XXXXXX";
	const int fd = mkstemp(filename);
	assert(fd >= 0);
	const char svg[] = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"20\"><rect width=\"10\" height=\"20\" fill=\"red\"/></svg>";
	const ssize_t written = write(fd, svg, sizeof(svg) - 1);
	const int closeResult = close(fd);
	assert(written == static_cast<ssize_t>(sizeof(svg) - 1));
	assert(closeResult == 0);

	ePtr<gPixmap> first, repeated, wider, taller, aspect, aligned, scaled, scaledAgain, uncached;
	loadSVG(first, filename, 1, 20, 40, 0, 0, 0);
	loadSVG(repeated, filename, 1, 20, 40, 0, 0, 0);
	assert(first && first.operator->() == repeated.operator->());
	loadSVG(wider, filename, 1, 21, 40, 0, 0, 0);
	loadSVG(taller, filename, 1, 20, 41, 0, 0, 0);
	loadSVG(aspect, filename, 1, 20, 40, 0, 1, 0);
	loadSVG(aligned, filename, 1, 20, 40, 0, 1, 2);
	assert(wider && taller && aspect && aligned);
	assert(first.operator->() != wider.operator->());
	assert(first.operator->() != taller.operator->());
	assert(first.operator->() != aspect.operator->());
	assert(aspect.operator->() != aligned.operator->());
	loadSVG(scaled, filename, 1, 0, 0, 1.0f, 0, 0);
	loadSVG(scaledAgain, filename, 1, 0, 0, 1.000001f, 0, 0);
	assert(scaled && scaledAgain && scaled.operator->() != scaledAgain.operator->());
	loadSVG(uncached, filename, 0, 20, 40, 0, 0, 0);
	assert(uncached && uncached.operator->() != first.operator->());

	const int appendFd = open(filename, O_WRONLY | O_APPEND);
	assert(appendFd >= 0);
	const ssize_t appended = write(appendFd, "\n", 1);
	const int appendCloseResult = close(appendFd);
	assert(appended == 1);
	assert(appendCloseResult == 0);
	ePtr<gPixmap> changed;
	loadSVG(changed, filename, 1, 20, 40, 0, 0, 0);
	assert(changed && changed.operator->() != first.operator->());
	clearPixmapCache();
	ePtr<gPixmap> cleared;
	loadSVG(cleared, filename, 1, 20, 40, 0, 0, 0);
	assert(cleared && cleared.operator->() != changed.operator->());
	clearPixmapCache();
	const int unlinkResult = unlink(filename);
	assert(unlinkResult == 0);
}

class GlyphDC : public gDC
{
public:
	bool hardware;
	std::vector<uint8_t> coverage;
	std::vector<gRGB> colors;

	GlyphDC(gUnmanagedSurface *surface, bool hardware)
		: gDC(new gPixmap(surface)), hardware(hardware), coverage(width * height, 0)
	{
	}

	bool isHardwareAccelerated() const override { return hardware; }

	void renderGlyph(const ePoint &pos, gPixmap *mask, const gRGB &color, const gRegion *clip) override
	{
		assert(hardware && mask && mask->surface && clip);
		const gUnmanagedSurface &source = *mask->surface;
		assert(source.bpp == 8 && source.bypp == 1);
		colors.push_back(color);
		if (!source.x || !source.y)
			return;
		assert(source.data && std::abs(source.stride) >= source.x);

		const eRect bounds(pos.x(), pos.y(), source.x, source.y);
		const uint8_t *pixels = static_cast<const uint8_t *>(source.data);
		for (const eRect &rect : clip->rects)
		{
			const eRect visible = bounds & rect & eRect(0, 0, width, height);
			for (int y = visible.top(); y < visible.bottom(); ++y)
				for (int x = visible.left(); x < visible.right(); ++x)
					if (pixels[(y - pos.y()) * source.stride + x - pos.x()] >> 4)
						coverage[y * width + x] = 1;
		}
	}
};

void compareCoverage(const char *text, int border, const gRegion &clip, const ePoint &offset, bool expectDrawing = true)
{
	std::vector<uint32_t> softwarePixels(width * height, 0);
	std::vector<uint32_t> hardwarePixels(width * height, 0);
	gUnmanagedSurface softwareSurface(width, height, 32);
	gUnmanagedSurface hardwareSurface(width, height, 32);
	softwareSurface.data = softwarePixels.data();
	hardwareSurface.data = hardwarePixels.data();
	GlyphDC software(&softwareSurface, false);
	GlyphDC hardware(&hardwareSurface, true);
	software.getClip() = clip;
	hardware.getClip() = clip;

	gFont font("glyph-test", 24);
	eTextPara paragraph(eRect(12, 8, 100, 26));
	paragraph.setFont(&font);
	const int result = paragraph.renderString(text, 0, border);
	assert(result == 0);
	paragraph.blit(software, offset, gRGB(0, 0, 0), gRGB(255, 255, 255), border != 0);
	paragraph.blit(hardware, offset, gRGB(0, 0, 0), gRGB(255, 255, 255), border != 0);

	assert(software.colors.empty());
	if (expectDrawing)
		assert(!hardware.colors.empty());
	else
		assert(hardware.colors.empty());
	int drawn = 0;
	for (int i = 0; i < width * height; ++i)
	{
		const bool softwareDrawn = softwarePixels[i] != 0;
		assert(softwareDrawn == (hardware.coverage[i] != 0));
		if (softwareDrawn)
		{
			bool insideClip = false;
			for (const eRect &rect : clip.rects)
				insideClip |= rect.contains(i % width, i / width);
			assert(insideClip);
		}
		drawn += softwareDrawn;
	}
	assert((drawn > 0) == expectDrawing);
}

void checkColors(const char *text, int marked, const std::vector<gRGB> &expected)
{
	std::vector<uint32_t> pixels(width * height, 0);
	gUnmanagedSurface surface(width, height, 32);
	surface.data = pixels.data();
	GlyphDC hardware(&surface, true);
	hardware.getClip() = gRegion(eRect(0, 0, width, height));
	gFont font("glyph-test", 24);
	eTextPara paragraph(eRect(0, 0, width, height));
	paragraph.setFont(&font);
	const int result = paragraph.renderString(text, 0, 0, marked);
	assert(result == 0);
	paragraph.blit(hardware, ePoint(0, 0), gRGB(3, 5, 7), gRGB(230, 240, 250));
	assert(hardware.colors == expected);
}
}

int main(int argc, char **argv)
{
#ifdef ENABLE_EGL_NATIVE_TESTS
	if (const char *mode = std::getenv("E2EGL_TEST_AUTO_FRAMEBUFFER")) {
		testFramebufferAutoInitialization(mode);
		return 0;
	}
	if (const char *failure = std::getenv("E2EGL_TEST_FBDC_FIXED_INFO_FAILURE")) {
		assert(!std::strcmp(failure, "startup") || !std::strcmp(failure, "resize"));
		testFramebufferFixedInfoFailure(!std::strcmp(failure, "resize"));
	}
#endif
#ifdef ENABLE_GLES_SHADERS
	if (const char *mode = std::getenv("E2EGL_TEST_STOP_SIGNAL_EXIT")) {
		gEGLTrialStopSignal signal;
		if (!std::strcmp(mode, "notifier")) {
			gEGLTrialChannel channel;
			gEGLTrialNotifier notifier(channel, signal);
			notifier.notifyFatal();
			std::abort();
		}
		if (!std::strcmp(mode, "uninitialized"))
			signal.requestOrExit();
		assert(signal.init());
		if (!std::strcmp(mode, "closed"))
			assert(close(signal.fd()) == 0);
		else
			assert(!std::strcmp(mode, "working"));
		signal.requestOrExit();
		assert(signal.consume());
		return 0;
	}
#endif
	assert(argc == 2);
	testRenderThread(argv[0]);
#ifdef ENABLE_EGL_NATIVE_TESTS
	if (std::getenv("E2EGL_TEST_RETAINED_SUPERVISED") || std::getenv("E2EGL_TEST_MAIN_TRIAL_INIT"))
		return 0;
#endif
	testSvgCache();
	testGridJustification();
	testRegionClipping();
	testSetClip();
	testFontAtlas();
	fontRenderClass renderer;
	const std::string added = renderer.AddFont(argv[1], "glyph-test", 100);
	assert(added == "glyph-test");

	const gRegion clipped = gRegion(eRect(0, 0, 37, height)) | gRegion(eRect(50, 0, 30, height));
	compareCoverage("AGy Z", 0, clipped, ePoint(-4, 3));
	compareCoverage("Border", 2, clipped, ePoint(-4, 3));
	compareCoverage("ABC", 0, gRegion(eRect(-10, -10, 40, 40)), ePoint(-4, 3));
	compareCoverage("ABC", 2, gRegion(eRect(-10, -10, 40, 40)), ePoint(-4, 3));
	compareCoverage("\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85", 0, clipped, ePoint(-4, 3));
	compareCoverage("\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85", 2, clipped, ePoint(-4, 3));
	compareCoverage("Hidden", 0, gRegion(eRect(130, 60, 10, 10)), ePoint(0, 0), false);
	compareCoverage("Hidden", 2, gRegion(eRect(0, 0, 10, height)), ePoint(0, 0), false);

	const gRGB foreground(230, 240, 250);
	const gRGB background(3, 5, 7);
	checkColors("A\\c00112233B\\CC", -1, {foreground, gRGB(0x00112233), foreground});
	checkColors("ABC", 1, {foreground, background, foreground});
#ifdef ENABLE_GLES_SHADERS
	testGlesShader();
#endif
	return 0;
}
