#include <lib/base/ebase.h>
#include <lib/gdi/fb.h>
#include <lib/gdi/grc.h>
#include <lib/gdi/gmaindc.h>
#include <lib/gdi/accel.h>
#include <lib/actions/action.h>
#include <lib/gui/elistbox.h>
#include <lib/gui/ewidget.h>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/gui/ewindowstyle.h>
#ifdef ENABLE_GLES_SHADERS
#include <lib/gdi/egl/gegl_trial_channel.h>
#endif

#include <atomic>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

std::size_t externalOpcodeSize();
std::size_t externalOpcodePayloadOffset();
std::size_t externalPainterSize();
std::size_t externalDCSize();
std::size_t externalFramebufferSize();
void testGraphicsABI(const char *pluginPath);
#ifdef ENABLE_GLES_SHADERS
void testEglContext();
void testEglPresenter(gRC &rc);
void testFramebufferFallback();
#endif
#ifdef ENABLE_EGL_NATIVE_TESTS
void testEglNative(gRC &rc, bool testWrapper);
void testIsolatedGraphicsInit();
void testIsolatedRetainedSupervisedStartup(const char *scenario);
void testIsolatedMainTrialStartup(const char *scenario);
#endif

namespace
{
class TestDC : public gDC
{
public:
	int calls = 0;

	void exec(const gOpcode *opcode) override
	{
		assert(opcode->opcode == gOpcode::flush);
		++calls;
	}
};

class TextOffsetDC : public gDC
{
public:
	void exec(const gOpcode *opcode) override
	{
		assert(opcode->opcode == gOpcode::renderText);
		*opcode->parm.renderText->offset = 51;
		free(opcode->parm.renderText->text);
		delete opcode->parm.renderText;
	}
};

class SelectionTestContent : public iListboxContent
{
	DECLARE_REF(SelectionTestContent);
	int m_cursor = 0;
	int m_saved = 0;
	int m_line = 0;

public:
	bool blendsPixmap = false;
	bool blendsSelectionPixmap() override { return blendsPixmap; }
	void cursorHome() override { m_cursor = 0; }
	void cursorEnd() override { m_cursor = size(); }
	int cursorMove(int count) override { return cursorSet(m_cursor + count); }
	int cursorValid() override { return m_cursor < size(); }
	int cursorSet(int index) override { m_cursor = std::max(0, std::min(index, size())); return 0; }
	int cursorGet() override { return m_cursor; }
	void cursorSave() override { m_saved = m_cursor; }
	void cursorRestore() override { m_cursor = m_saved; }
	void cursorSaveLine(int line) override { m_line = line; }
	int cursorRestoreLine() override { return m_line; }
	int size() override { return 4; }
	void setSize(const eSize &) override {}
	void paint(gPainter &, eWindowStyle &, const ePoint &, int) override {}
	int getItemHeight() override { return 10; }
};

DEFINE_REF(SelectionTestContent);

class SelectionRecordingDC : public gDC
{
public:
	int cancels = 0;
	int moves = 0;
	gSelectionBarStyle bar;

	bool supportsListboxAnimations() const override { return true; }
	void exec(const gOpcode *opcode) override
	{
		if (opcode->opcode == gOpcode::sendListboxSelection)
		{
			if (opcode->parm.setListboxSelection)
			{
				++moves;
				bar = opcode->parm.setListboxSelection->bar;
			}
			else
				++cancels;
		}
		discardOpcode(opcode);
	}
};

// The instance is published before its creator holds a reference.
class ConstructingMainDC : public gMainDC
{
	int &m_destroyed;
public:
	ConstructingMainDC(gRC &rc, int &destroyed)
		: gMainDC(static_cast<gPixmap *>(nullptr)), m_destroyed(destroyed)
	{
		rc.invoke([]() {});
		assert(destroyed == 0);
	}
	~ConstructingMainDC() override { ++m_destroyed; }
	void setResolution(int, int, int) override {}
};

void testMainDCConstruction(gRC &rc)
{
	int destroyed = 0;
	ePtr<ConstructingMainDC> dc = new ConstructingMainDC(rc, destroyed);
	assert(destroyed == 0);
	dc = nullptr;
	assert(destroyed == 1);
}

void testSelectionPixmapMotion(gRC &rc)
{
	ePtr<eActionMap> actionMap;
	if (eActionMap::getInstance(actionMap))
		actionMap = new eActionMap;
	gAccel accel;
	eWidget root(nullptr);
	eListbox list(&root);
	list.setScrollbarMode(eListbox::showNever);
	list.resize(eSize(40, 40));
	ePtr<SelectionTestContent> content = new SelectionTestContent;
	list.setContent(content);
	list.m_selection_motion_cancel = false;
	list.m_key_move = true;
	list.moveSelection(eListbox::moveDown);
	assert(list.m_selection_motion_pending);

	ePtr<gPixmap> pixmap = new gPixmap(eSize(4, 4), 32, gPixmap::accelNever);
	list.setSelectionPixmap(pixmap);
	assert(!list.m_selection_motion_pending && list.m_selection_motion_cancel);
	list.m_selection_motion_cancel = false;
	list.setSelectionPixmap(pixmap);
	assert(!list.m_selection_motion_cancel);

	list.setStyle(new eWindowStyleSimple);
	ePtr<SelectionRecordingDC> dc = new SelectionRecordingDC;
	gRegion region(eRect(0, 0, 40, 40));
	const auto paint = [&]() {
		{
			gPainter painter(dc);
			static_cast<eWidget &>(list).event(eWidget::evtPaint, &region, &painter);
		}
		rc.invoke([]() {});
		assert(!list.m_selection_motion_pending && !list.m_selection_motion_cancel);
	};

	// A vertical list centres the pixmap in the height of the row.
	list.moveSelection(eListbox::moveDown);
	assert(list.m_selection_motion_pending && !list.m_selection_motion_cancel);
	paint();
	assert(dc->cancels == 0 && dc->moves == 1);
	assert(dc->bar.pixmap.operator->() == pixmap.operator->() && !dc->bar.pixmapBlend);
	assert(dc->bar.pixmapRect == eRect(0, 3, 4, 4) && dc->bar.colors.size() == 1);

	// The service list blends it at the origin; below a transparent list nothing is known.
	content->blendsPixmap = true;
	list.getLocalStyle()->is_set.transparent_background = true;
	list.moveSelection(eListbox::moveUp);
	paint();
	assert(dc->cancels == 0 && dc->moves == 2);
	assert(dc->bar.pixmapBlend && dc->bar.pixmapRect == eRect(0, 0, 4, 4) && dc->bar.colors.empty());

	// A style change between the move and the paint is honoured.
	list.moveSelection(eListbox::moveDown);
	list.getLocalStyle()->m_selection = new gPixmap(eSize(4, 4), 16, gPixmap::accelNever);
	paint();
	assert(dc->cancels == 1 && dc->moves == 2);
	dc->bar.pixmap = nullptr;
}

void testTextOffsetLifetime(gRC &rc)
{
	ePtr<TextOffsetDC> dc = new TextOffsetDC;
	std::promise<void> release;
	std::future<void> released = release.get_future();
	while (!rc.tryInvokeAsync([&]() { released.wait(); }))
		std::this_thread::yield();

	std::weak_ptr<int> pending;
	{
		std::shared_ptr<int> offset = std::make_shared<int>(0);
		pending = offset;
		gPainter painter(dc);
		painter.renderText(eRect(0, 0, 10, 10), "text", 0, gRGB(), 0, -1, offset);
	}
	assert(!pending.expired());
	release.set_value();
	rc.invoke([]() {});
	assert(pending.expired());
}

void testBorrowedTextOffset(gRC &rc)
{
	ePtr<TextOffsetDC> dc = new TextOffsetDC;
	int offset = 0;
	gPainter painter(dc);
	painter.renderText(eRect(0, 0, 10, 10), "text", 0, gRGB(), 0, -1, &offset);
	rc.invoke([]() {});
	assert(offset == 51);
}

void testRoundedRootComposition(gRC &rc)
{
	gAccel accel;
	ePtr<gPixmap> pixels = new gPixmap(eSize(24, 24), 32, gPixmap::accelNever);
	ePtr<gDC> dc = new gDC(pixels);
	eWidgetDesktop desktop(eSize(24, 24));
	desktop.setDC(dc);
	eWidget back(nullptr), front(nullptr);
	back.setZPosition(0);
	back.resize(eSize(24, 24));
	back.setBackgroundColor(gRGB(255, 0, 0));
	desktop.addRootWidget(&back);
	front.setZPosition(1);
	front.move(ePoint(4, 4));
	front.resize(eSize(16, 16));
	front.setBackgroundColor(gRGB(0, 0, 255));
	front.setCornerRadius(6, 15);
	desktop.addRootWidget(&front);
	back.show();
	front.show();

	const auto paint = [&]() {
		desktop.paint();
		rc.invoke([]() {});
	};
	const auto pixel = [&](int x, int y) {
		const uint8_t *row = static_cast<const uint8_t *>(pixels->surface->data) + y * pixels->surface->stride;
		return reinterpret_cast<const uint32_t *>(row)[x];
	};
	paint();
	assert(!(back.m_visible_with_childs & gRegion(eRect(4, 4, 1, 1))).empty());
	assert((back.m_visible_with_childs & gRegion(eRect(12, 12, 1, 1))).empty());
	assert(pixel(4, 4) == 0xffff0000);
	assert(pixel(12, 12) == 0xff0000ff);
	assert(pixel(1, 1) == 0xffff0000);
	const uint32_t edge = pixel(5, 5);
	assert(((edge >> 16) & 0xff) > 0 && (edge & 0xff) > 0);

	back.setBackgroundColor(gRGB(0, 255, 0));
	back.invalidate();
	paint();
	assert(pixel(4, 4) == 0xff00ff00);
	assert(pixel(12, 12) == 0xff0000ff);

	front.setCornerRadius(0, 0);
	paint();
	assert(pixel(4, 4) == 0xff0000ff);

	front.setCornerRadius(6, gPixmap::RADIUS_TOP_LEFT);
	paint();
	assert(pixel(4, 4) == 0xff00ff00);
	assert(pixel(19, 4) == 0xff0000ff);
	assert(pixel(4, 19) == 0xff0000ff);

	front.setTransparent(1);
	paint();
	assert(pixel(12, 12) == 0xff00ff00);

	front.hide();
	back.hide();
	desktop.removeRootWidget(&front);
	desktop.removeRootWidget(&back);
	rc.invoke([]() {});
}

void testSelectionWindowCoverage(gRC &rc)
{
	gAccel accel;
	ePtr<gPixmap> pixels = new gPixmap(eSize(24, 24), 32, gPixmap::accelNever);
	ePtr<gDC> dc = new gDC(pixels);
	eWidgetDesktop desktop(eSize(24, 24));
	desktop.setDC(dc);
	eWidget back(nullptr), front(nullptr), missing(nullptr);
	back.setZPosition(0);
	back.resize(eSize(24, 24));
	back.setBackgroundColor(gRGB(255, 0, 0));
	front.setZPosition(1);
	front.move(ePoint(4, 4));
	front.resize(eSize(8, 8));
	desktop.addRootWidget(&back);
	desktop.addRootWidget(&front);
	back.show();
	front.show();

	const eRect area(0, 0, 24, 24);
	const auto covered = [&](int x, int y) {
		return !(desktop.selectionWindowsInFront(&back, area) & gRegion(eRect(x, y, 1, 1))).empty();
	};
	front.setModal(2);
	front.setBackgroundColor(gRGB(0, 0, 0, 0));
	assert(covered(5, 5) && !covered(1, 1));
	front.clearBackgroundColor();
	assert(covered(5, 5) && !covered(1, 1));
	front.setBackgroundColor(gRGB(0, 0, 0, 128));
	assert(covered(5, 5) && covered(1, 1));
	front.setModal(1);
	assert(covered(5, 5) && !covered(1, 1));

	// The window can be blended only once its own buffer exists with the right size.
	gSelectionWindow window;
	assert(!desktop.selectionWindowsInFront(&back, area, &window).empty() && !window.picture);
	pixels->surface->clut.data = new gRGB[256];
	pixels->surface->clut.colors = 256;
	desktop.paint();
	rc.invoke([]() {});
	assert(desktop.selectionWindowsInFront(&back, area, &window).empty());
	assert(window.picture && window.picture->size() == eSize(8, 8) && window.rect == eRect(4, 4, 8, 8));
	assert(covered(5, 5));
	window = gSelectionWindow();
	front.setModal(2);
	assert(!desktop.selectionWindowsInFront(&back, area, &window).empty() && !window.picture);
	front.setModal(1);
	front.hide();
	assert(!covered(5, 5) && !covered(1, 1));
	assert(!(desktop.selectionWindowsInFront(&missing, area) & gRegion(eRect(1, 1, 1, 1))).empty());

	back.hide();
	desktop.removeRootWidget(&front);
	desktop.removeRootWidget(&back);
	rc.invoke([]() {});
}

void testSelectionWidgetCoverage(gRC &rc)
{
	gAccel accel;
	ePtr<gPixmap> pixels = new gPixmap(eSize(24, 24), 32, gPixmap::accelNever);
	ePtr<gDC> dc = new gDC(pixels);
	eWidgetDesktop desktop(eSize(24, 24));
	desktop.setDC(dc);
	eWidget root(nullptr);
	root.resize(eSize(24, 24));
	desktop.addRootWidget(&root);
	{
		eWidget behind(&root), container(&root), aboveContainer(&root);
		behind.setZPosition(-1);
		behind.setTransparent(1);
		behind.move(ePoint(14, 6));
		behind.resize(eSize(1, 1));
		container.move(ePoint(2, 2));
		container.resize(eSize(16, 16));
		aboveContainer.setTransparent(1);
		aboveContainer.move(ePoint(11, 6));
		aboveContainer.resize(eSize(2, 2));
		eWidget list(&container), aboveList(&container);
		list.move(ePoint(3, 3));
		list.resize(eSize(10, 10));
		aboveList.setTransparent(1);
		aboveList.move(ePoint(6, 4));
		aboveList.resize(eSize(2, 2));
		eWidget child(&list);
		child.setTransparent(1);
		child.move(ePoint(1, 1));
		child.resize(eSize(2, 2));
		root.show();

		const auto covered = [&](int x, int y) {
			return !(list.selectionCoveredRegion() & gRegion(eRect(x, y, 1, 1))).empty();
		};
		assert(covered(1, 1));
		assert(covered(3, 1));
		assert(covered(6, 1));
		assert(!covered(9, 1));
		aboveList.hide();
		assert(!covered(3, 1));
		aboveContainer.hide();
		assert(!covered(6, 1));
		child.hide();
		assert(!covered(1, 1));
	}
	root.hide();
	desktop.removeRootWidget(&root);
	rc.invoke([]() {});
}
}

void testRenderThread(const char *executable)
{
	assert(externalOpcodeSize() == sizeof(gOpcode));
	assert(externalOpcodePayloadOffset() == offsetof(gOpcode, parm));
	assert(externalPainterSize() == sizeof(gPainter));
	assert(externalDCSize() == sizeof(gDC));
	assert(externalFramebufferSize() == sizeof(fbClass));

	const std::string executablePath(executable);
	const std::string::size_type separator = executablePath.find_last_of('/');
	const std::string pluginPath = (separator == std::string::npos ? std::string("./") : executablePath.substr(0, separator + 1)) + "test_graphics_legacy_abi.so";
	testGraphicsABI(pluginPath.c_str());

	eApplication app;
#ifdef ENABLE_EGL_NATIVE_TESTS
	if (const char *scenario = std::getenv("E2EGL_TEST_MAIN_TRIAL_INIT")) {
		testIsolatedMainTrialStartup(scenario);
		return;
	}
	if (std::getenv("E2EGL_TEST_RETAINED_SUPERVISED")) {
		const char *scenario = std::getenv("E2EGL_TEST_SELECTED_STARTUP");
		assert(scenario && !std::getenv("E2EGL_TEST_ISOLATED_INIT"));
		testIsolatedRetainedSupervisedStartup(scenario);
		return;
	}
	if (std::getenv("E2EGL_TEST_ISOLATED_INIT")) {
		assert(!std::getenv("E2EGL_TEST_SELECTED_STARTUP"));
		assert(!std::getenv("E2EGL_TEST_TRIAL_CONTINUE"));
		testIsolatedGraphicsInit();
		return;
	}
#endif
	ePtr<gRC> rc = new gRC;
	ePtr<TestDC> dc = new TestDC;
	const pthread_t caller = pthread_self();
	pthread_t renderer;
	int value = 0;

	rc->invoke([&]() {
		renderer = pthread_self();
		assert(!pthread_equal(caller, renderer));
		value = 1;
		rc->invoke([&]() {
			assert(pthread_equal(renderer, pthread_self()));
			value = 2;
		});
	});
	assert(value == 2);

	gOpcode flush;
	flush.opcode = gOpcode::flush;
	flush.dc = dc.grabRef();
	rc->submit(flush);
	rc->invoke([&]() { assert(dc->calls == 1); });
	testTextOffsetLifetime(*rc);
	testBorrowedTextOffset(*rc);
	testMainDCConstruction(*rc);
	testSelectionPixmapMotion(*rc);
	testRoundedRootComposition(*rc);
	testSelectionWindowCoverage(*rc);
	testSelectionWidgetCoverage(*rc);

	std::atomic<int> count{0};
	std::vector<std::thread> threads;
	for (int i = 0; i < 4; ++i)
		threads.emplace_back([&]() {
			for (int j = 0; j < 20; ++j)
				rc->invoke([&]() { ++count; });
		});
	for (auto &thread : threads)
		thread.join();
	assert(count == 80);
	assert(!rc->tryInvokeAsync({}));

	std::promise<void> blocked, release;
	std::future<void> blockedFuture = blocked.get_future();
	std::future<void> releaseFuture = release.get_future();
	std::thread holder([&]() {
		rc->invoke([&]() {
			blocked.set_value();
			releaseFuture.wait();
		});
	});
	blockedFuture.wait();
	std::atomic<int> asyncCount{0};
#ifdef ENABLE_GLES_SHADERS
	using StopStatus = gEGLTrialStopMonitor::Outcome;
	using ProbeOutcome = gEGLTrialProgressProbe::Outcome;
	gEGLTrialProgressProbe progress(*rc);
	assert(progress.poll() == ProbeOutcome::pending);
	assert(progress.poll() == ProbeOutcome::pending);
	{
		gEGLTrialProgressProbe abandoned(*rc);
		assert(abandoned.poll() == ProbeOutcome::pending);
	}
	gEGLTrialStopMonitor completed;
	assert(!completed.start(0));
	assert(completed.start(10000) && !completed.start(10000));
	assert(completed.status() == StopStatus::pending);
	assert(completed.complete(true) && !completed.complete(false));
	assert(completed.status() == StopStatus::succeeded);
	gEGLTrialStopMonitor expiredOnCompletion;
	assert(expiredOnCompletion.start(10));
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	assert(!expiredOnCompletion.complete(true));
	assert(expiredOnCompletion.status() == StopStatus::timedOut);

	eMainloop watchLoop;
	gEGLTrialStopMonitor blockedStop;
	const auto watchStart = std::chrono::steady_clock::now();
	assert(blockedStop.start(80));
	std::atomic<bool> lateCompletionAccepted{true};
	assert(rc->tryInvokeAsync([&]() { lateCompletionAccepted.store(blockedStop.complete(true)); }));
	for (int i = 0; i < MAXSIZE - 4; ++i)
		assert(rc->tryInvokeAsync([&]() { ++asyncCount; }));
	gEGLTrialProgressProbe busyProbe(*rc);
	assert(busyProbe.poll() == ProbeOutcome::queueBusy);
	assert(progress.poll() == ProbeOutcome::pending);
	bool timeoutObserved = false;
	ePtr<eTimer> watchTimer = eTimer::create(&watchLoop);
	watchTimer->timeout.connect([&]() {
		if (blockedStop.status() == StopStatus::timedOut) {
			timeoutObserved = true;
			watchTimer->stop();
		}
	});
	watchTimer->start(5);
	const auto watchLimit = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (!timeoutObserved && std::chrono::steady_clock::now() < watchLimit)
		watchLoop.iterate(10);
	assert(timeoutObserved);
	assert(std::chrono::steady_clock::now() - watchStart >= std::chrono::milliseconds(80));
	assert(blockedStop.status() == StopStatus::timedOut);
#else
	for (int i = 0; i < MAXSIZE - 1; ++i)
		assert(rc->tryInvokeAsync([&]() { ++asyncCount; }));
#endif
	assert(!rc->tryInvokeAsync([&]() { ++asyncCount; }));
	assert(asyncCount == 0);
	release.set_value();
	holder.join();
	rc->invoke([&]() {
#ifdef ENABLE_GLES_SHADERS
		assert(asyncCount == MAXSIZE - 4 && !lateCompletionAccepted.load());
		assert(blockedStop.status() == StopStatus::timedOut);
#else
		assert(asyncCount == MAXSIZE - 1);
#endif
	});
#ifdef ENABLE_GLES_SHADERS
	assert(progress.poll() == ProbeOutcome::progressed);
	auto queueProbe = [](gEGLTrialProgressProbe &probe) {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		ProbeOutcome outcome;
		do {
			outcome = probe.poll();
			if (outcome == ProbeOutcome::queueBusy) {
				assert(std::chrono::steady_clock::now() < deadline);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		} while (outcome == ProbeOutcome::queueBusy);
		assert(outcome == ProbeOutcome::pending);
	};
	queueProbe(progress);
	queueProbe(busyProbe);
	rc->invoke([]() {});
	assert(progress.poll() == ProbeOutcome::progressed);
	assert(busyProbe.poll() == ProbeOutcome::progressed);
	rc->invoke([]() { testEglContext(); });
	testEglPresenter(*rc);
	testFramebufferFallback();
#endif
#ifdef ENABLE_EGL_NATIVE_TESTS
	if (std::getenv("E2EGL_TEST_NATIVE_WINDOW"))
		testEglNative(*rc, true);
#endif
	rc = nullptr;
}
