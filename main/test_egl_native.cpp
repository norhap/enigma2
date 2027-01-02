#include <lib/gdi/egl/gegl_presenter.h>
#include <lib/gdi/egl/gegl_fallback_presenter.h>
#include <lib/gdi/egl/gegl_dc.h>
#include <lib/gdi/egl/gegl_trial_channel.h>
#include <lib/gdi/egl/gegl_framebuffer_handover.h>
#include <lib/gdi/egl/gframebuffer_copy.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/accel.h>
#include <lib/gdi/gfbdc.h>
#include <lib/gdi/grc.h>
#include <lib/gui/ewidget.h>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/gui/ewindow.h>
#include "egl_trial_start.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#ifdef NDEBUG
#error "EGL native window tests require assertions"
#endif

void testTuxtxtWrapper(eApplication &app, const std::function<void()> &suspend,
	const std::function<void()> &resume, const std::function<void()> &whileOpen,
	bool shareRetainedFramebuffer);
void testTuxtxtRestoreFailure();
void testTuxtxtSuspendFailure();
void testTuxtxtLockFailure();
void testFramebufferRegistration(gRC &rc, gPixmap *pixmap, INativeWindowProvider &window);
void testEglWithRetainedFramebuffer(gRC &rc, gPixmap *pixmap, INativeWindowProvider &window);
bool testFramebufferIsLive();
bool testRetainedFramebufferIsLocked();
bool getIsolatedEGLFramebufferAutoInitSize(eSize &size);
bool createIsolatedEGLFramebufferTrialDC(gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out);
EGLFramebufferTrialStartResult startIsolatedEGLFramebufferTrial(gRC &rc, INativeWindowProvider &provider,
	gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out);
EGLFramebufferTrialStartResult initializeIsolatedEGLTrialGraphics(
	INativeWindowProvider &provider, gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out);
EGLFramebufferTrialStartResult initializeIsolatedEGLDirectGraphics(
	INativeWindowProvider &provider, gEGLTrialStopSignal &stopSignal, ePtr<gEGLDC> &out);
bool testResizeFramebufferAutoInit(int width, int height);
void setEGLTestDesktop(eWidgetDesktop *desktop);

namespace
{
class X11TestWindow : public INativeWindowProvider
{
	Display *m_display = nullptr;
	Window m_window = 0;

public:
	bool failInit = false;
	bool failSuspend = false;
	bool allowFallback = true;
	int suspendFailures = 0;
	int initCalls = 0;
	int suspendCalls = 0;
	int requestedWidth = 0;
	int requestedHeight = 0;
	std::function<void()> onSuspend;

	bool init(int width, int height) override
	{
		++initCalls;
		requestedWidth = width;
		requestedHeight = height;
		assert(!m_display && !m_window);
		m_display = XOpenDisplay(nullptr);
		assert(m_display);
		if (failInit)
			return false;
		m_window = XCreateSimpleWindow(m_display, DefaultRootWindow(m_display),
			0, 0, width, height, 0, 0, 0);
		assert(m_window);
		XMapWindow(m_display, m_window);
		XSync(m_display, False);
		return true;
	}

	EGLNativeDisplayType getNativeDisplay() override
	{
		return static_cast<EGLNativeDisplayType>(m_display);
	}

	EGLNativeWindowType getNativeWindow() override
	{
		return static_cast<EGLNativeWindowType>(m_window);
	}

	bool suspend() override
	{
		++suspendCalls;
		assert(eglGetCurrentContext() == EGL_NO_CONTEXT);
		if (onSuspend)
			onSuspend();
		if (failSuspend || suspendFailures > 0) {
			failSuspend = false;
			if (suspendFailures > 0)
				--suspendFailures;
			return false;
		}
		if (m_window)
			XDestroyWindow(m_display, m_window);
		m_window = 0;
		if (m_display)
			XCloseDisplay(m_display);
		m_display = nullptr;
		return true;
	}

	bool allowsFramebufferFallback() const override
	{
		return allowFallback && !m_display && !m_window;
	}

	void checkColor(bool red, bool green = false)
	{
		assert(m_display && m_window);
		XSync(m_display, False);
		XWindowAttributes attributes;
		assert(XGetWindowAttributes(m_display, m_window, &attributes));
		XImage *image = XGetImage(m_display, m_window, 0, 0, 16, 16, AllPlanes, ZPixmap);
		assert(image);
		const unsigned long pixel = XGetPixel(image, 1, 1);
		assert((pixel & attributes.visual->red_mask) == (red ? attributes.visual->red_mask : 0));
		assert((pixel & attributes.visual->green_mask) == (green ? attributes.visual->green_mask : 0));
		assert((pixel & attributes.visual->blue_mask) == (red || green ? 0 : attributes.visual->blue_mask));
		XDestroyImage(image);
	}
};

class CountingPixmap : public gPixmap
{
	int &m_destroyed;
public:
	CountingPixmap(gUnmanagedSurface *surface, int &destroyed)
		: gPixmap(surface), m_destroyed(destroyed) {}
	~CountingPixmap() override { ++m_destroyed; }
};

class TestMainDC : public gMainDC
{
public:
	explicit TestMainDC(gPixmap *pixmap) : gMainDC(pixmap) {}
	void setResolution(int, int, int) override {}
};

// Test-only model; this does not implement teletext or framebuffer ownership.
class TestVisualTeletext
{
	enum class State { ready, open, failed };
	gEGLDC &m_dc;
	INativeWindowProvider &m_provider;
	std::function<bool(const gUnmanagedSurface &)> m_fallback;
	std::function<bool()> m_open;
	std::function<bool()> m_close;
	State m_state = State::ready;

public:
	TestVisualTeletext(gEGLDC &dc, INativeWindowProvider &provider,
		std::function<bool(const gUnmanagedSurface &)> fallback,
		std::function<bool()> open, std::function<bool()> close)
		: m_dc(dc), m_provider(provider), m_fallback(fallback), m_open(open), m_close(close) {}

	bool open()
	{
		if (m_state != State::ready)
			return false;
		m_state = State::failed;
		if (!m_dc.stop() || !m_open())
			return false;
		m_state = State::open;
		return true;
	}

	bool close()
	{
		if (m_state != State::open)
			return false;
		m_state = State::failed;
		if (!m_close() || !m_dc.startWindow(m_provider, m_fallback))
			return false;
		m_state = State::ready;
		return true;
	}
};

// Test-only bootstrap. Selection is serialized before any desktop consumer.
class TestStartupSelection
{
	bool m_attempted = false;

public:
	enum class Event { ready, notReady, presentationFailure, resolutionFailure };
	std::unique_ptr<gEGLTrialNotifier> notifier;
	ePtr<TestMainDC> framebuffer;
	ePtr<gEGLDC> egl;
	gEGLDC::MainStartResult result = gEGLDC::MainStartResult::invalidState;
	std::vector<Event> events;
	gEGLTrialChannel *channel = nullptr;
	gEGLTrialStopSignal *stopSignal = nullptr;

	bool notificationFailed() const { return notifier && notifier->notificationFailed(); }

	bool select(bool useEgl, gRC &rc, gPixmap *pixmap, X11TestWindow &window)
	{
		if (m_attempted)
			return false;
		m_attempted = true;
		ePtr<gMainDC> existing;
		if (gMainDC::getInstance(existing) == 0)
			return false;
		if (!useEgl) {
			framebuffer = new TestMainDC(pixmap);
			return true;
		}
		egl = new gEGLDC(pixmap);
		assert(!channel || stopSignal);
		if (channel)
			notifier.reset(new gEGLTrialNotifier(*channel, *stopSignal));
		assert(egl->setReadinessObserver([this](bool ready) {
			events.push_back(ready ? Event::ready : Event::notReady);
			if (notifier)
				notifier->notifyReadiness(ready);
		}));
		assert(egl->setPresentationFailureObserver([this]() {
			events.push_back(Event::presentationFailure);
			if (notifier)
				notifier->notifyFatal();
		}));
		assert(egl->setResolutionFailureObserver([this]() {
			events.push_back(Event::resolutionFailure);
			if (notifier)
				notifier->notifyFatal();
		}));
		assert(egl->setSuspendOnPresentationFailure(true));
		result = egl->startAsMain(rc, window);
		return result == gEGLDC::MainStartResult::selected;
	}
};

void testStartupSelection(gRC &rc, gPixmap *pixmap)
{
	ePtr<gMainDC> current;
	{
		X11TestWindow window;
		TestStartupSelection startup;
		assert(startup.select(false, rc, pixmap, window));
		assert(window.initCalls == 0 && !startup.egl);
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == startup.framebuffer.operator->());
		assert(!startup.select(true, rc, pixmap, window));
		current = nullptr;
		startup.framebuffer = nullptr;
		assert(gMainDC::getInstance(current) == -1);
	}
	{
		X11TestWindow window;
		ePtr<TestMainDC> existing = new TestMainDC(pixmap);
		TestStartupSelection startup;
		assert(!startup.select(true, rc, pixmap, window));
		assert(!startup.egl && window.initCalls == 0);
		ePtr<gEGLDC> candidate = new gEGLDC(pixmap);
		assert(candidate->startAsMain(rc, window) == gEGLDC::MainStartResult::mainPresent);
		assert(candidate->stopAsMain(rc) == gEGLDC::MainStopResult::invalidState);
		assert(window.initCalls == 0);
		candidate = nullptr;
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == existing.operator->());
		current = nullptr;
		existing = nullptr;
		assert(gMainDC::getInstance(current) == -1);
	}
	{
		X11TestWindow window;
		ePtr<gEGLDC> candidate = new gEGLDC(pixmap);
		rc.invoke([&]() {
			assert(candidate->startWindow(window, [](const gUnmanagedSurface &) { return false; }));
		});
		assert(candidate->startAsMain(rc, window) == gEGLDC::MainStartResult::invalidState);
		assert(candidate->stopAsMain(rc) == gEGLDC::MainStopResult::invalidState);
		assert(window.initCalls == 1 && window.suspendCalls == 0 && gMainDC::getInstance(current) == -1);
		rc.invoke([&]() { assert(candidate->stop()); });
		candidate = nullptr;
	}
	for (const bool releaseConfirmed : {false, true}) {
		X11TestWindow window;
		window.failInit = true;
		window.allowFallback = releaseConfirmed;
		ePtr<gEGLDC> candidate = new gEGLDC(pixmap);
		assert(candidate->startAsMain(rc, window) == gEGLDC::MainStartResult::failedStopped);
		assert(!candidate->usingFallback() && window.allowsFramebufferFallback() == releaseConfirmed);
		assert(gMainDC::getInstance(current) == -1);
		candidate = nullptr;
	}
	{
		X11TestWindow window;
		TestStartupSelection startup;
		assert(startup.select(true, rc, pixmap, window));
		assert(startup.egl->startAsMain(rc, window) == gEGLDC::MainStartResult::mainPresent);
		assert(!startup.framebuffer && !startup.egl->usingFallback());
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == startup.egl.operator->());
		assert(!startup.egl->isPresentingEGL() && startup.events.empty());
		{
			eWidget root(nullptr);
			eWidgetDesktop desktop(eSize(16, 16));
			desktop.setDC(current);
			root.resize(eSize(4, 4));
			root.setBackgroundColor(gRGB(255, 0, 0));
			desktop.addRootWidget(&root);
			root.show();
			desktop.paint();
			rc.invoke([&]() {
				assert(startup.egl->isPresentingEGL());
				assert(startup.events.size() == 1 && startup.events[0] == TestStartupSelection::Event::ready);
				window.checkColor(true);
				glEnable(0);
			});
			{
				gPainter painter(startup.egl);
				painter.flush();
			}
			rc.invoke([&]() {
				assert(!startup.egl->isPresentingEGL() && startup.egl->islocked());
				assert(startup.events.size() == 3);
				assert(startup.events[1] == TestStartupSelection::Event::notReady);
				assert(startup.events[2] == TestStartupSelection::Event::presentationFailure);
				assert(!startup.egl->usingFallback() && !startup.framebuffer);
			});
		}
		current = nullptr;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		assert(startup.events.size() == 3);
		startup.egl = nullptr;
		assert(gMainDC::getInstance(current) == -1);
	}
	{
		X11TestWindow window;
		TestStartupSelection startup;
		assert(startup.select(true, rc, pixmap, window));
		assert(startup.events.empty() && !startup.egl->isPresentingEGL());
		rc.invoke([&]() { glEnable(0); });
		{
			gPainter painter(startup.egl);
			painter.flush();
		}
		rc.invoke([&]() {
			assert(!startup.egl->isPresentingEGL() && startup.egl->islocked());
			assert(startup.events.size() == 1);
			assert(startup.events[0] == TestStartupSelection::Event::presentationFailure);
			assert(!startup.egl->usingFallback() && !startup.framebuffer);
		});
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == startup.egl.operator->());
		assert(!startup.select(false, rc, pixmap, window));
		current = nullptr;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		assert(startup.events.size() == 1);
		startup.egl = nullptr;
		assert(gMainDC::getInstance(current) == -1);
	}
	{
		X11TestWindow window;
		TestStartupSelection startup;
		assert(startup.select(true, rc, pixmap, window));
		window.suspendFailures = 1;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::cleanupPending);
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == startup.egl.operator->());
		current = nullptr;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		assert(gMainDC::getInstance(current) == -1);
		startup.egl = nullptr;
	}
	{
		X11TestWindow window;
		TestStartupSelection startup;
		assert(startup.select(true, rc, pixmap, window));
		window.allowFallback = false;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::unregisterPending);
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == startup.egl.operator->());
		current = nullptr;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::unregisterPending);
		window.allowFallback = true;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		assert(gMainDC::getInstance(current) == -1);
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::invalidState);
		startup.egl = nullptr;
	}
	{
		X11TestWindow window;
		window.failInit = true;
		window.allowFallback = false;
		window.suspendFailures = 3;
		TestStartupSelection startup;
		assert(!startup.select(true, rc, pixmap, window));
		assert(startup.result == gEGLDC::MainStartResult::cleanupPending && window.suspendCalls == 3);
		assert(!startup.framebuffer && !startup.egl->usingFallback());
		assert(gMainDC::getInstance(current) == -1);
		assert(!startup.select(false, rc, pixmap, window));
		assert(startup.egl->startAsMain(rc, window) == gEGLDC::MainStartResult::invalidState);
		assert(window.suspendCalls == 3);
		rc.invoke([&]() { assert(startup.egl->stop()); });
		assert(!window.allowsFramebufferFallback());
		startup.egl = nullptr;
		assert(gMainDC::getInstance(current) == -1);
	}
}

void testStartupChannel(gRC &rc, gPixmap *pixmap)
{
	using Ack = gEGLTrialChannel::Acknowledgment;
	{
		int sockets[2], acknowledgment[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
		assert(pipe(acknowledgment) == 0);
		gEGLTrialChannel channel;
		gEGLTrialStopSignal stopSignal;
		assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
		X11TestWindow window;
		TestStartupSelection startup;
		startup.channel = &channel;
		startup.stopSignal = &stopSignal;
		assert(startup.select(true, rc, pixmap, window));
		unsigned char event = 0xff;
		assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == -1);
		assert(errno == EAGAIN || errno == EWOULDBLOCK);
		assert(channel.checkAcknowledgment() == Ack::pending);
		{
			gPainter painter(startup.egl);
			painter.flush();
		}
		rc.invoke([&]() { assert(startup.egl->isPresentingEGL()); });
		assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x01);
		event = 0x06;
		assert(write(acknowledgment[1], &event, 1) == 1);
		assert(channel.checkAcknowledgment() == Ack::acknowledged);
		rc.invoke([&]() { glEnable(0); });
		{
			gPainter painter(startup.egl);
			painter.flush();
		}
		rc.invoke([&]() {
			assert(startup.egl->islocked() && !startup.egl->isPresentingEGL());
			assert(!startup.notificationFailed() && !startup.egl->usingFallback() && !startup.framebuffer);
		});
		assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x00);
		assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x02);
		assert(stopSignal.consume());
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		startup.egl = nullptr;
		channel.close();
		assert(close(sockets[0]) == 0 && close(acknowledgment[1]) == 0);
	}
	{
		int sockets[2], acknowledgment[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
		assert(pipe(acknowledgment) == 0);
		gEGLTrialChannel channel;
		gEGLTrialStopSignal stopSignal;
		assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
		X11TestWindow window;
		TestStartupSelection startup;
		startup.channel = &channel;
		startup.stopSignal = &stopSignal;
		assert(startup.select(true, rc, pixmap, window));
		assert(close(sockets[0]) == 0);
		{
			gPainter painter(startup.egl);
			painter.flush();
		}
		rc.invoke([&]() {
			assert(startup.egl->isPresentingEGL());
			assert(startup.notificationFailed() && !startup.egl->usingFallback() && !startup.framebuffer);
		});
		assert(stopSignal.consume());
		assert(!startup.select(false, rc, pixmap, window));
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		assert(stopSignal.consume());
		startup.egl = nullptr;
		channel.close();
		assert(close(acknowledgment[1]) == 0);
	}
	for (int scenario = 0; scenario < 3; ++scenario) {
		const bool presented = scenario == 1;
		const bool closedChannel = scenario == 2;
		int sockets[2], acknowledgment[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
		assert(pipe(acknowledgment) == 0);
		gEGLTrialChannel channel;
		gEGLTrialStopSignal stopSignal;
		assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
		X11TestWindow window;
		TestStartupSelection startup;
		startup.channel = &channel;
		startup.stopSignal = &stopSignal;
		assert(startup.select(true, rc, pixmap, window));
		if (closedChannel)
			assert(close(sockets[0]) == 0);
		unsigned char event = 0xff;
		if (presented) {
			{
				gPainter painter(startup.egl);
				painter.flush();
			}
			rc.invoke([&]() { assert(startup.egl->isPresentingEGL()); });
			assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x01);
		}
		ePtr<gMainDC> current;
		assert(gMainDC::getInstance(current) == 0);
		current->setResolution(32, 16, 32);
		assert(startup.egl->islocked() && !startup.egl->isPresentingEGL());
		if (presented)
			assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x00);
		if (!closedChannel)
			assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x02);
		assert(stopSignal.consume() && startup.notificationFailed() == closedChannel);
		current->setResolution(16, 16, 32);
		assert(!stopSignal.consume());
		current = nullptr;
		assert(startup.egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		startup.egl = nullptr;
		channel.close();
		if (!closedChannel)
			assert(close(sockets[0]) == 0);
		assert(close(acknowledgment[1]) == 0);
	}
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
}

void testSupervisedStartup(gRC &rc, const char *scenario, bool retainedFramebuffer)
{
	const bool failBefore = !std::strcmp(scenario, "failure-before");
	const bool failAfter = !std::strcmp(scenario, "failure-after");
	const bool cleanupPending = !std::strcmp(scenario, "cleanup-pending");
	const bool unregisterPending = !std::strcmp(scenario, "unregister-pending");
	const bool startupCleanupPending = !std::strcmp(scenario, "startup-cleanup-pending") ||
		!std::strcmp(scenario, "startup-cleanup-timeout");
	assert(failBefore || failAfter || cleanupPending || unregisterPending || startupCleanupPending ||
		!std::strcmp(scenario, "approve"));
	assert((!cleanupPending && !unregisterPending && !startupCleanupPending) || retainedFramebuffer);
	const char *selectedPath = std::getenv("E2EGL_TEST_SELECTED_MARKER");
	const char *firstFramePath = std::getenv("E2EGL_TEST_FIRST_FRAME");
	const char *awaitingApprovalPath = std::getenv("E2EGL_TEST_AWAITING_APPROVAL");
	const char *continuePath = std::getenv("E2EGL_TEST_TRIAL_CONTINUE");
	assert(selectedPath && firstFramePath && awaitingApprovalPath && continuePath);

	std::vector<uint32_t> pixels(16 * 16, 0);
	gUnmanagedSurface surface(16, 16, 32);
	surface.data = pixels.data();
	ePtr<gPixmap> pixmap = new gPixmap(&surface);
	gEGLTrialChannel channel;
	gEGLTrialStopSignal stopSignal;
	assert(channel.adoptFromEnvironment() && stopSignal.init());
	gEGLTrialNotifier notifier(channel, stopSignal);
	X11TestWindow window;
	TestStartupSelection startup;
	ePtr<gEGLDC> trial;
	auto waitForFile = [](const char *path) {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
		while (access(path, F_OK) != 0) {
			assert(errno == ENOENT && std::chrono::steady_clock::now() < deadline);
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
	};
	if (retainedFramebuffer) {
		assert(gAccel::getInstance() && testFramebufferIsLive());
		if (startupCleanupPending) {
			const char *pendingPath = std::getenv("E2EGL_TEST_CLEANUP_PENDING");
			const char *retryPath = std::getenv("E2EGL_TEST_CLEANUP_RETRY");
			assert(pendingPath && retryPath);
			window.failInit = true;
			window.allowFallback = false;
			window.suspendFailures = 3;
			assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, trial) ==
				EGLFramebufferTrialStartResult::cleanupPending);
			ePtr<gMainDC> current;
			assert(trial && window.suspendCalls == 3 && gMainDC::getInstance(current) == -1);
			assert(gAccel::getInstance() && testFramebufferIsLive() && !window.allowsFramebufferFallback());
			assert(channel.checkAcknowledgment() == gEGLTrialChannel::Acknowledgment::pending);
			const int pending = open(pendingPath, O_WRONLY | O_CREAT | O_EXCL, 0600);
			assert(pending >= 0 && close(pending) == 0);
			std::fprintf(stderr, "[EGL retained] startup cleanup pending; waiting for retry\n");
			std::fflush(stderr);
			waitForFile(retryPath);
			assert(gAccel::getInstance() && testFramebufferIsLive() && !window.allowsFramebufferFallback());
			rc.invoke([&]() { assert(trial->stop()); });
			assert(gMainDC::getInstance(current) == -1 && !window.allowsFramebufferFallback());
			trial = nullptr;
			std::fprintf(stderr, "[EGL retained] startup cleanup retry completed; release unconfirmed\n");
			std::fflush(stderr);
			assert(channel.notifyFatal());
			std::this_thread::sleep_for(std::chrono::seconds(5));
			assert(false && "supervisor did not stop the failed startup");
		}
		assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, trial) == EGLFramebufferTrialStartResult::selected);
		std::fprintf(stderr, "[EGL retained] selected with initialized simulated framebuffer\n");
		std::fflush(stderr);
	} else {
		startup.channel = &channel;
		startup.stopSignal = &stopSignal;
		assert(startup.select(true, rc, pixmap, window));
		assert(startup.events.empty());
		trial = startup.egl;
	}
	assert(!trial->isPresentingEGL());
	assert(channel.checkAcknowledgment() == gEGLTrialChannel::Acknowledgment::pending);
	ePtr<gMainDC> mainDC;
	assert(gMainDC::getInstance(mainDC) == 0 && mainDC.operator->() == trial.operator->());

	const int marker = open(selectedPath, O_WRONLY | O_CREAT | O_EXCL, 0600);
	assert(marker >= 0 && close(marker) == 0);
	waitForFile(firstFramePath);
	{
		eWidget root(nullptr);
		eWidgetDesktop desktop(eSize(16, 16));
		desktop.setDC(mainDC);
		root.resize(eSize(4, 4));
		root.setBackgroundColor(gRGB(255, 0, 0));
		desktop.addRootWidget(&root);
		root.show();
		if (failBefore) {
			std::fprintf(stderr, "[EGL selected] failing before first frame\n");
			std::fflush(stderr);
			rc.invoke([&]() { glEnable(0); });
		}
		desktop.paint();
		rc.invoke([&]() {
			if (!failBefore) {
				assert(trial->isPresentingEGL());
				window.checkColor(true);
			}
		});
	}
	if (failBefore) {
		std::this_thread::sleep_for(std::chrono::seconds(5));
		assert(false && "supervisor did not stop the failed first frame");
	}

	using Ack = gEGLTrialChannel::Acknowledgment;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
	Ack acknowledgment;
	do {
		acknowledgment = channel.checkAcknowledgment();
		assert(acknowledgment != Ack::failed && std::chrono::steady_clock::now() < deadline);
		if (acknowledgment == Ack::pending)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
	} while (acknowledgment == Ack::pending);
	rc.invoke([&]() {
		assert(trial->approveTeletextForTrial(channel) == gEGLDC::TeletextApproval::pending);
		assert(!trial->suspendForTeletext());
	});
	const int awaiting = open(awaitingApprovalPath, O_WRONLY | O_CREAT | O_EXCL, 0600);
	assert(awaiting >= 0 && close(awaiting) == 0);
	waitForFile(continuePath);
	using Approval = gEGLDC::TeletextApproval;
	Approval approval;
	const auto approvalDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
	do {
		rc.invoke([&]() { approval = trial->approveTeletextForTrial(channel); });
		assert(approval != Approval::failed && std::chrono::steady_clock::now() < approvalDeadline);
		if (approval == Approval::pending)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
	} while (approval == Approval::pending);
	rc.invoke([&]() {
		assert(trial->suspendForTeletext());
		assert(trial->resumeAfterTeletext(true));
	});
	{
		gPainter painter(trial);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(trial->isPresentingEGL());
		window.checkColor(true);
	});
	std::fprintf(stderr, "[EGL selected] approved simulated teletext redraw passed\n");
	if (failAfter) {
		std::fprintf(stderr, "[EGL selected] failing after approval\n");
		std::fflush(stderr);
		rc.invoke([&]() { glEnable(0); });
		{
			gPainter painter(trial);
			painter.flush();
		}
		std::this_thread::sleep_for(std::chrono::seconds(5));
		assert(false && "supervisor did not stop the failed selected startup");
	}
	mainDC = nullptr;
	if (cleanupPending || unregisterPending) {
		const char *pendingPath = std::getenv("E2EGL_TEST_CLEANUP_PENDING");
		const char *retryPath = std::getenv("E2EGL_TEST_CLEANUP_RETRY");
		assert(pendingPath && retryPath);
		if (cleanupPending) {
			window.suspendFailures = 1;
			assert(trial->stopAsMain(rc) == gEGLDC::MainStopResult::cleanupPending);
		} else {
			window.allowFallback = false;
			assert(trial->stopAsMain(rc) == gEGLDC::MainStopResult::unregisterPending);
			assert(!trial->isPresentingEGL());
			assert(trial->stopAsMain(rc) == gEGLDC::MainStopResult::unregisterPending);
		}
		assert(gMainDC::getInstance(mainDC) == 0 && mainDC.operator->() == trial.operator->());
		assert(gAccel::getInstance() && testFramebufferIsLive() && !window.allowsFramebufferFallback());
		mainDC = nullptr;
		const int pending = open(pendingPath, O_WRONLY | O_CREAT | O_EXCL, 0600);
		assert(pending >= 0 && close(pending) == 0);
		std::fprintf(stderr, "[EGL retained] %s pending; waiting for retry\n",
			cleanupPending ? "cleanup" : "unregister");
		std::fflush(stderr);
		waitForFile(retryPath);
		assert(gAccel::getInstance() && testFramebufferIsLive() && !window.allowsFramebufferFallback());
		if (unregisterPending)
			window.allowFallback = true;
	}
	assert(trial->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	if (cleanupPending || unregisterPending) {
		assert(gMainDC::getInstance(mainDC) == -1 && window.allowsFramebufferFallback());
		std::fprintf(stderr, "[EGL retained] %s retry completed\n",
			cleanupPending ? "cleanup" : "unregister");
	}
	startup.egl = nullptr;
	trial = nullptr;
	assert(channel.finish());
	std::fprintf(stderr, "[EGL selected] stopped cleanly\n");
	std::fflush(stderr);
}
}

void testMainTrialGraphicsInitialization(const char *scenario)
{
	const bool direct = !std::strcmp(scenario, "direct");
	const bool directResolutionFailure = !std::strcmp(scenario, "direct-resolution-failure");
	const bool directTeletextFailure = !std::strcmp(scenario, "direct-teletext-failure");
	if (direct || directResolutionFailure || directTeletextFailure) {
		gEGLTrialStopSignal stopSignal;
		assert(stopSignal.init());
		X11TestWindow window;
		ePtr<gEGLDC> dc;
		assert(initializeIsolatedEGLDirectGraphics(window, stopSignal, dc) ==
			EGLFramebufferTrialStartResult::selected);
		assert(dc && gRC::getInstance());
		gRC &rc = *gRC::getInstance();
		rc.invoke([&]() {
			if (directResolutionFailure)
				assert(!dc->requestFixedResolution(0, 0, 32));
			else {
				assert(dc->suspendForTeletext());
				assert(dc->resumeAfterTeletext(!directTeletextFailure) == !directTeletextFailure);
			}
		});
		if (directResolutionFailure || directTeletextFailure)
			assert(stopSignal.consume());
		assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		return;
	}
	const bool selected = !std::strcmp(scenario, "selected");
	const bool failed = !std::strcmp(scenario, "failed");
	const bool pending = !std::strcmp(scenario, "cleanup-pending");
	const bool shutdownReturned = !std::strcmp(scenario, "shutdown-returned");
	const bool shutdownRefused = !std::strcmp(scenario, "shutdown-refused");
	const bool shutdownStopFailed = !std::strcmp(scenario, "shutdown-stop-failed");
	const bool shutdownCancelled = !std::strcmp(scenario, "shutdown-cancelled");
	const bool shutdown = shutdownReturned || shutdownRefused || shutdownStopFailed || shutdownCancelled;
	assert(selected || failed || pending || shutdown);
	int sockets[2], acknowledgment[2];
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
	assert(pipe(acknowledgment) == 0);
	{
		gEGLTrialChannel channel;
		gEGLTrialStopSignal stopSignal;
		assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
		gEGLTrialNotifier notifier(channel, stopSignal);
		X11TestWindow window;
		window.failInit = failed || pending;
		if (pending) {
			window.suspendFailures = 3;
			window.allowFallback = false;
		}
		ePtr<gEGLDC> trial;
		const auto result = initializeIsolatedEGLTrialGraphics(window, notifier, trial);
		assert(trial && gAccel::getInstance() && testFramebufferIsLive() && gRC::getInstance());
		gRC &rc = *gRC::getInstance();
		ePtr<gMainDC> current;
		if (shutdown) {
			assert(result == EGLFramebufferTrialStartResult::selected);
			window.allowFallback = false;
			window.suspendFailures = shutdownStopFailed ? 1 : 0;
			std::thread::id owner;
			window.onSuspend = [&]() { owner = std::this_thread::get_id(); };
			std::atomic<int> releaseCalls(0);
			std::promise<void> blocked, proceed;
			auto unblocked = proceed.get_future().share();
			if (shutdownCancelled) {
				assert(rc.tryInvokeAsync([&]() { blocked.set_value(); unblocked.wait(); }));
				blocked.get_future().wait();
			}
			auto state = requestEGLTrialShutdown(rc, trial, [&]() {
				assert(std::this_thread::get_id() == owner);
				assert(!window.allowsFramebufferFallback());
				++releaseCalls;
				return !shutdownRefused;
			});
			if (shutdownCancelled) {
				auto queued = EGLTrialShutdownStatus::queued;
				assert(state->compare_exchange_strong(queued, EGLTrialShutdownStatus::cancelled));
				proceed.set_value();
				rc.invoke([]() {});
			} else {
				const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
				while (state->load() == EGLTrialShutdownStatus::queued ||
					state->load() == EGLTrialShutdownStatus::running) {
					assert(std::chrono::steady_clock::now() < deadline);
					std::this_thread::sleep_for(std::chrono::milliseconds(10));
				}
			}
			const auto expected = shutdownReturned ? EGLTrialShutdownStatus::releaseCallsReturned :
				shutdownRefused ? EGLTrialShutdownStatus::releaseRefused :
				shutdownStopFailed ? EGLTrialShutdownStatus::stopFailed : EGLTrialShutdownStatus::cancelled;
			assert(state->load() == expected);
			assert(releaseCalls.load() == (shutdownReturned || shutdownRefused ? 1 : 0));
			assert(gMainDC::getInstance(current) == 0 && current.operator->() == trial.operator->());
			current = nullptr;
			window.allowFallback = true;
			assert(trial->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
			std::fprintf(stderr, "[EGL trial] isolated orderly shutdown passed: %s\n", scenario);
		} else if (selected) {
			assert(result == EGLFramebufferTrialStartResult::selected);
			assert(gMainDC::getInstance(current) == 0 && current.operator->() == trial.operator->());
			assert(!trial->isPresentingEGL());
			{
				gPainter painter(trial);
				painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
				painter.setForegroundColor(gRGB(255, 0, 0));
				painter.fill(eRect(0, 0, 16, 16));
				painter.flush();
			}
			rc.invoke([&]() { assert(trial->isPresentingEGL()); });
			unsigned char event = 0;
			assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x01);
			EGLTrialApproval approval;
			assert(approval.poll(rc, channel, *trial) == EGLTrialApproval::Result::pending);
			const unsigned char ack = 0x06;
			assert(write(acknowledgment[1], &ack, 1) == 1);
			assert(approval.poll(rc, channel, *trial) == EGLTrialApproval::Result::pending);
			const unsigned char accepted = 0x05;
			assert(send(sockets[0], &accepted, 1, 0) == 1);
			assert(approval.poll(rc, channel, *trial) == EGLTrialApproval::Result::approved);
			{
				int invalidSockets[2], invalidAck[2];
				assert(socketpair(AF_UNIX, SOCK_STREAM, 0, invalidSockets) == 0);
				assert(pipe(invalidAck) == 0);
				gEGLTrialChannel invalidChannel;
				assert(invalidChannel.adopt(invalidSockets[1], invalidAck[0]));
				const unsigned char invalid = 0x07;
				assert(write(invalidAck[1], &invalid, 1) == 1);
				EGLTrialApproval invalidApproval;
				assert(invalidApproval.poll(rc, invalidChannel, *trial) == EGLTrialApproval::Result::failed);
				assert(close(invalidSockets[0]) == 0 && close(invalidAck[1]) == 0);
			}
			current = nullptr;
			assert(trial->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		} else {
			assert(result == (pending ? EGLFramebufferTrialStartResult::cleanupPending :
				EGLFramebufferTrialStartResult::failedStopped));
			assert(gMainDC::getInstance(current) == -1);
			if (pending) {
				bool stopped = false;
				rc.invoke([&]() { stopped = trial->stop(); });
				assert(stopped && !window.allowsFramebufferFallback());
			}
		}
		assert(gMainDC::getInstance(current) == -1);
		trial = nullptr;
	}
	assert(close(sockets[0]) == 0 && close(acknowledgment[1]) == 0);
}

void testRetainedSupervisedStartup(gRC &rc, const char *scenario)
{
	Display *anchor = XOpenDisplay(nullptr);
	assert(anchor);
	testSupervisedStartup(rc, scenario, true);
	XCloseDisplay(anchor);
}

static void testVisualTeletextWrapper(gRC &rc, gPixmap *pixmap,
	std::vector<uint32_t> &pixels, bool retainedFramebuffer, bool lockFailure = false)
{
	auto checkFramebuffer = [&]() {
		if (retainedFramebuffer)
			assert(testFramebufferIsLive());
	};
	checkFramebuffer();
	ePtr<gEGLDC> visual = new gEGLDC(pixmap);
	X11TestWindow window;
	window.allowFallback = false;
	int suspensions = 0, resumptions = 0, openChecks = 0;
	assert(visual->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(!getDesktop(0));
	eWidget root(nullptr);
	eWidgetDesktop desktop(eSize(16, 16));
	desktop.setDC(visual);
	root.resize(eSize(16, 16));
	root.setBackgroundColor(gRGB(255, 0, 0));
	desktop.addRootWidget(&root);
	root.show();
	setEGLTestDesktop(&desktop);
	desktop.paint();
	rc.invoke([&]() { window.checkColor(true); });
	auto suspend = [&]() {
		checkFramebuffer();
		if (retainedFramebuffer)
			assert(!testRetainedFramebufferIsLocked());
		assert(visual->islocked());
		assert(visual->stopAsMain(rc) == gEGLDC::MainStopResult::invalidState);
		rc.invoke([&]() { assert(!visual->unregisterAsMain()); });
		assert(!window.allowsFramebufferFallback());
		++suspensions;
	};
	auto resume = [&]() {
		checkFramebuffer();
		if (retainedFramebuffer)
			assert(!testRetainedFramebufferIsLocked());
		assert(visual->islocked());
		++resumptions;
	};
	auto whileOpen = [&]() {
		checkFramebuffer();
		if (retainedFramebuffer)
			assert(testRetainedFramebufferIsLocked());
		assert(visual->islocked());
		ePtr<gMainDC> current;
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == visual.operator->());
		gPainter blocked(visual);
		blocked.resetClip(gRegion(eRect(0, 0, 16, 16)));
		blocked.setForegroundColor(gRGB(0, 0, 255));
		blocked.fill(eRect(0, 0, 16, 16));
		blocked.flush();
		root.setBackgroundColor(gRGB(0, 0, 255));
		desktop.paint();
		rc.invoke([&]() { assert(pixels[1 * 16 + 1] == 0xffff0000); });
		++openChecks;
	};
	assert(eApp);
	testTuxtxtWrapper(*eApp, suspend, resume, whileOpen, retainedFramebuffer);
	assert(suspensions == 3 && resumptions == 3 && openChecks == 2);
	checkFramebuffer();
	if (retainedFramebuffer)
		assert(!testRetainedFramebufferIsLocked());
	desktop.paint();
	rc.invoke([&]() {
		assert(visual->isPresentingEGL());
		window.checkColor(false);
	});
	setEGLTestDesktop(nullptr);
	if (lockFailure)
		testTuxtxtLockFailure();
	else if (retainedFramebuffer)
		testTuxtxtRestoreFailure();
	else {
		window.failSuspend = true;
		testTuxtxtSuspendFailure();
	}
	assert(visual->islocked());
	assert(visual->stopAsMain(rc) == gEGLDC::MainStopResult::unregisterPending);
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == 0 && current.operator->() == visual.operator->());
	current = nullptr;
	window.allowFallback = true;
	assert(visual->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	assert(gMainDC::getInstance(current) == -1);
	{
		ePtr<gEGLDC> guarded = new gEGLDC(pixmap);
		assert(guarded->setReadinessObserver([](bool) {}));
		assert(guarded->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
		rc.invoke([&]() { assert(!guarded->suspendForTeletext() && !guarded->islocked()); });
		assert(guarded->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	}
	{
		int sockets[2], ack[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0 && pipe(ack) == 0);
		gEGLTrialChannel channel;
		assert(channel.adopt(sockets[1], ack[0]));
		ePtr<gEGLDC> supervised = new gEGLDC(pixmap);
		int fatal = 0;
		assert(supervised->setReadinessObserver([&](bool ready) { assert(channel.notify(ready)); }));
		assert(supervised->setSuspendOnPresentationFailure(true));
		assert(supervised->setPresentationFailureObserver([&]() {
			++fatal;
			assert(channel.notifyFatal());
		}));
		assert(supervised->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
		{
			gPainter painter(supervised);
			painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
			painter.setForegroundColor(gRGB(255, 0, 0));
			painter.fill(eRect(0, 0, 16, 16));
			painter.flush();
		}
		rc.invoke([&]() { assert(supervised->isPresentingEGL()); });
		unsigned char event = 0xff;
		assert(recv(sockets[0], &event, 1, 0) == 1 && event == 0x01);
		assert(write(ack[1], "\x06", 1) == 1);
		assert(channel.checkAcknowledgment() == gEGLTrialChannel::Acknowledgment::acknowledged);
		rc.invoke([&]() {
			assert(supervised->approveTeletextForTrial(channel) == gEGLDC::TeletextApproval::pending);
			assert(!supervised->suspendForTeletext());
		});
		assert(send(sockets[0], "\x05", 1, 0) == 1);
		rc.invoke([&]() {
			assert(supervised->approveTeletextForTrial(channel) == gEGLDC::TeletextApproval::approved);
			assert(supervised->suspendForTeletext());
		});
		assert(recv(sockets[0], &event, 1, 0) == 1 && event == 0x00);
		rc.invoke([&]() { assert(supervised->resumeAfterTeletext(true)); });
		{
			gPainter painter(supervised);
			painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
			painter.setForegroundColor(gRGB(0, 0, 255));
			painter.fill(eRect(0, 0, 16, 16));
			painter.flush();
		}
		rc.invoke([&]() { assert(supervised->isPresentingEGL()); });
		assert(recv(sockets[0], &event, 1, 0) == 1 && event == 0x01);
		rc.invoke([&]() {
			assert(supervised->suspendForTeletext());
			assert(!supervised->resumeAfterTeletext(false));
		});
		assert(fatal == 1);
		assert(recv(sockets[0], &event, 1, 0) == 1 && event == 0x00);
		assert(recv(sockets[0], &event, 1, 0) == 1 && event == 0x02);
		assert(supervised->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		assert(channel.finish());
		assert(recv(sockets[0], &event, 1, 0) == 1 && event == 0x03);
		assert(close(sockets[0]) == 0 && close(ack[1]) == 0);
	}
	{
		int sockets[2], ack[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0 && pipe(ack) == 0);
		gEGLTrialChannel channel;
		assert(channel.adopt(sockets[1], ack[0]));
		assert(channel.checkApproval() == gEGLTrialChannel::Approval::failed);
		assert(write(ack[1], "\x06", 1) == 1);
		assert(channel.checkAcknowledgment() == gEGLTrialChannel::Acknowledgment::acknowledged);
		assert(send(sockets[0], "\x06", 1, 0) == 1);
		assert(channel.checkApproval() == gEGLTrialChannel::Approval::failed);
		assert(channel.acknowledgmentFd() == -1);
		assert(close(sockets[0]) == 0 && close(ack[1]) == 0);
	}
	checkFramebuffer();
	std::fprintf(stderr, "[EGL test] teletext wrapper with simulated EGL coordination passed\n");
	if (retainedFramebuffer)
		std::fprintf(stderr, "[EGL test] shared simulated framebuffer teletext lifecycle passed\n");
}

void testScaledSoftwareResolution(gRC &rc)
{
	gAccel accel;
	int sockets[2], acknowledgment[2];
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
	assert(pipe(acknowledgment) == 0);
	gEGLTrialChannel channel;
	gEGLTrialStopSignal stopSignal;
	assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
	gEGLTrialNotifier notifier(channel, stopSignal);
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createSupervisedSoftwareDC(eSize(16, 16), notifier, dc, true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	unsigned char event = 0xff;
	rc.invoke([&]() { window.checkColor(true); });
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x01);
	{
		gPainter stale(dc);
		dc->setResolution(1920, 1080, 32);
		ePtr<gPixmap> resized;
		assert(dc->getPixmap(resized) == 0 && resized->size() == eSize(1920, 1080));
		assert(!dc->islocked() && window.initCalls == 1 && window.suspendCalls == 0);
		assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == -1 && errno == EAGAIN);
		stale.resetClip(gRegion(eRect(0, 0, 1920, 1080)));
		stale.setForegroundColor(gRGB(255, 0, 0));
		stale.fill(eRect(0, 0, 1920, 1080));
		stale.flush();
		rc.invoke([&]() {
			const auto *pixels = static_cast<const uint32_t *>(resized->surface->data);
			assert(pixels[0] == 0);
		});
	}
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 1920, 1080)));
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 1920, 1080));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->isPresentingEGL());
		window.checkColor(false);
		assert(!dc->requestFixedResolution(0, 1080, 32));
		assert(dc->islocked() && !dc->isPresentingEGL());
	});
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x00);
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x02);
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	dc = nullptr;
	assert(gEGLDC::createSupervisedSoftwareDC(eSize(16, 16), notifier, dc, true));
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() { assert(dc->isPresentingEGL()); });
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x01);
	rc.invoke([&]() {
		glEnable(0);
		assert(!dc->requestFixedResolution(32, 32, 32));
		assert(dc->islocked() && !dc->isPresentingEGL());
	});
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x00);
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x02);
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	dc = nullptr;
	channel.close();
	assert(close(sockets[0]) == 0 && close(acknowledgment[1]) == 0);
}

void testExperimentalGPUFill(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalGPUFill(true));
	assert(dc->setExperimentalTextureScene(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(!dc->setExperimentalGPUFill(false));
	ePtr<gPixmap> pixmap;
	assert(dc->getPixmap(pixmap) == 0);
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setBackgroundColor(gRGB(10, 20, 30, 40));
		painter.clear();
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(1, 1, 2, 2));
		painter.fill(gRegion(eRect(4, 4, 1, 1)) | gRegion(eRect(6, 6, 1, 1)));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->syncForExternalAccess());
		const auto *pixels = static_cast<const uint32_t *>(pixmap->surface->data);
		assert(dc->gpuFillCount() == 3 && dc->isPresentingEGL());
		assert(pixels[0] == 0xd70a141e && pixels[17] == 0xffff0000);
		assert(pixels[4 * 16 + 4] == 0xffff0000 && pixels[6 * 16 + 6] == 0xffff0000);
		static_cast<uint32_t *>(pixmap->surface->data)[0] = 0xff123456;
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(10, 10, 1, 1));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->syncForExternalAccess());
		const auto *pixels = static_cast<const uint32_t *>(pixmap->surface->data);
		assert(dc->gpuFillCount() == 4 && pixels[0] == 0xff123456);
		assert(pixels[10 * 16 + 10] == 0xff0000ff);
	});
	dc->setResolution(8, 8, 32);
	assert(dc->getPixmap(pixmap) == 0 && pixmap->size() == eSize(8, 8));
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 8, 8)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 8, 8));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->syncForExternalAccess());
		assert(dc->gpuFillCount() == 5 && dc->isPresentingEGL());
		assert(static_cast<const uint32_t *>(pixmap->surface->data)[0] == 0xffff0000);
		glEnable(0);
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 8, 8)));
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 1, 1));
		painter.flush();
	}
	rc.invoke([&]() {
		// The pending GL error fails the retained fill; the readback fill recovers on a new scene.
		assert(dc->syncForExternalAccess());
		assert(dc->gpuFillCount() == 6 && dc->isPresentingEGL());
		assert(static_cast<const uint32_t *>(pixmap->surface->data)[0] == 0xff0000ff);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testExperimentalTextureScene(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(!dc->setExperimentalTextureScene(false));
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> source = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	auto *sourcePixels = static_cast<uint32_t *>(source->surface->data);
	sourcePixels[0] = 0xff102030;
	sourcePixels[1] = 0xff405060;
	sourcePixels[2] = 0xff708090;
	sourcePixels[3] = 0xffa0b0c0;
	rc.invoke([&]() {
		auto *pixels = static_cast<uint32_t *>(target->surface->data);
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(0, 0, 16, 16));
		dc->exec(&clip);

		auto blit = [&](int x, int y) {
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			source->AddRef();
			op.parm.blit->pixmap = source;
			op.parm.blit->position = eRect(x, y, 0, 0);
			op.parm.blit->clip = eRect();
			op.parm.blit->flags = 0;
			dc->exec(&op);
		};
		blit(0, 0);
		assert(pixels[0] == 0);

		gOpcode notification = {};
		for (auto command : {gOpcode::sendShow, gOpcode::sendHide}) {
			notification.opcode = command;
			notification.parm.setShowHideInfo = new gOpcode::para::psetShowHideInfo;
			dc->exec(&notification);
			assert(pixels[0] == 0);
		}
#ifdef USE_LIBVUGLES2
		notification.opcode = gOpcode::sendShowItem;
		notification.parm.setShowItemInfo = new gOpcode::para::psetShowItemInfo;
		dc->exec(&notification);
		assert(pixels[0] == 0);
		notification.opcode = gOpcode::setFlush;
		notification.parm.setFlush = new gOpcode::para::psetFlush;
		dc->exec(&notification);
		assert(pixels[0] == 0);
		notification.opcode = gOpcode::setView;
		notification.parm.setViewInfo = new gOpcode::para::psetViewInfo;
		dc->exec(&notification);
		assert(pixels[0] == 0);
#endif

		gOpcode color = {};
		color.opcode = gOpcode::setForegroundColorRGB;
		color.parm.setColorRGB = new gOpcode::para::psetColorRGB;
		color.parm.setColorRGB->color = gRGB(255, 0, 0);
		dc->exec(&color);

		gOpcode offset = {};
		offset.opcode = gOpcode::setOffset;
		offset.parm.setOffset = new gOpcode::para::psetOffset;
		offset.parm.setOffset->value = ePoint(1, 1);
		offset.parm.setOffset->rel = 0;
		dc->exec(&offset);

		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(2, 2, 1, 1));
		dc->exec(&clip);
		blit(2, 2);
		assert(pixels[0] == 0 && pixels[3 * 16 + 3] == 0);
		assert(dc->syncForExternalAccess());
		assert(pixels[0] == sourcePixels[0] && pixels[3 * 16 + 3] == sourcePixels[0]);
		assert(pixels[3 * 16 + 4] == 0);

		offset.parm.setOffset = new gOpcode::para::psetOffset;
		offset.parm.setOffset->value = ePoint(0, 0);
		offset.parm.setOffset->rel = 0;
		dc->exec(&offset);
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.blit(source, ePoint(-1, 0));
		painter.blit(source, ePoint(2, 2));
		painter.flush();
	}
	rc.invoke([&]() {
		const auto *pixels = static_cast<const uint32_t *>(target->surface->data);
		assert(dc->textureBlitCount() == 4 && dc->isPresentingEGL());
		assert(pixels[0] == sourcePixels[1] && pixels[16] == sourcePixels[3]);
		assert(pixels[2 * 16 + 2] == sourcePixels[0]);
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.blit(source, ePoint(5, 5));
		painter.setForegroundColor(gRGB(0, 255, 0));
		painter.fill(eRect(6, 6, 1, 1));
		painter.flush();
	}
	rc.invoke([&]() {
		const auto *pixels = static_cast<const uint32_t *>(target->surface->data);
		assert(dc->textureBlitCount() == 5 && pixels[5 * 16 + 5] == sourcePixels[0]);
		assert(pixels[6 * 16 + 6] == 0xff00ff00);
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.blit(source, ePoint(8, 8));
		rc.invoke([&]() {
			auto *pixels = static_cast<uint32_t *>(target->surface->data);
			assert(dc->textureBlitCount() == 6 && pixels[8 * 16 + 8] == sourcePixels[0]);
			pixels[0] = 0xff123456;
		});
		painter.flush();
	}
	rc.invoke([&]() {
		const auto *pixels = static_cast<const uint32_t *>(target->surface->data);
		assert(pixels[0] == 0xff123456 && dc->isPresentingEGL());
		assert(dc->suspendForTeletext());
		assert(dc->resumeAfterTeletext(true));
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.blit(source, ePoint(10, 10));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->textureBlitCount() == 7 && dc->isPresentingEGL());
		glEnable(0);
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.blit(source, ePoint(12, 12));
		painter.flush();
	}
	rc.invoke([&]() {
		const auto *pixels = static_cast<const uint32_t *>(target->surface->data);
		assert(dc->textureBlitCount() == 7 && pixels[12 * 16 + 12] == sourcePixels[0]);
		assert(dc->isPresentingEGL());
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

class SelectionProbeDC : public gDC
{
	std::function<void()> m_probe;

public:
	explicit SelectionProbeDC(std::function<void()> probe) : m_probe(std::move(probe)) {}
	void exec(const gOpcode *opcode) override
	{
		assert(opcode->opcode == gOpcode::flush);
		m_probe();
	}
};

void testSelectionRenderDispatch(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	ePtr<gPixmap> source = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	for (int y = 0; y < 2; ++y) {
		auto *row = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(source->surface->data) +
			y * source->surface->stride);
		std::fill_n(row, 2, 0xffff0000);
	}
	gSelectionMotion::setSpeed(100);

	std::promise<void> blocked, release;
	auto blockedFuture = blocked.get_future();
	auto releaseFuture = release.get_future();
	while (!rc.tryInvokeAsync([&]() { blocked.set_value(); releaseFuture.wait(); }))
		std::this_thread::yield();
	blockedFuture.wait();

	std::promise<void> firstSeen, continueFirst, pendingSeen, secondSeen;
	auto firstFuture = firstSeen.get_future();
	auto continueFuture = continueFirst.get_future();
	auto pendingFuture = pendingSeen.get_future();
	auto secondFuture = secondSeen.get_future();
	ePtr<SelectionProbeDC> firstProbe = new SelectionProbeDC([&]() {
		assert(dc->selectionDeadline());
		firstSeen.set_value();
		continueFuture.wait();
	});
	ePtr<SelectionProbeDC> secondProbe = new SelectionProbeDC([&]() {
		assert(dc->selectionDeadline());
		secondSeen.set_value();
	});
	ePtr<SelectionProbeDC> pendingProbe = new SelectionProbeDC([&]() {
		assert(!dc->selectionDeadline());
		pendingSeen.set_value();
	});
	const auto submitProbe = [&rc](SelectionProbeDC *probe) {
		gOpcode opcode = {};
		opcode.opcode = gOpcode::flush;
		opcode.dc = probe;
		opcode.dc->AddRef();
		rc.submit(opcode);
	};

	gSelectionMotionSpec first;
	first.source = 1;
	first.from = eRect(0, 0, 2, 2);
	first.to = eRect(0, 4, 2, 2);
	first.bar.colors.push_back(gRGB(255, 0, 0));
	gPainter painter(dc);
	painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
	painter.blit(source, ePoint(0, 0));
	painter.flush();
	painter.resetClip(gRegion());
	painter.clear();
	painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
	painter.sendListboxSelection(&first);
	painter.blit(source, ePoint(0, 4));
	painter.flush();
	submitProbe(firstProbe);
	release.set_value();
	firstFuture.wait();

	gSelectionMotionSpec second = first;
	second.from = first.to;
	second.to = eRect(0, 8, 2, 2);
	painter.resetClip(gRegion());
	painter.clear();
	painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
	painter.sendListboxSelection(&second);
	submitProbe(pendingProbe);
	painter.blit(source, ePoint(0, 8));
	painter.flush();
	submitProbe(secondProbe);
	continueFirst.set_value();
	pendingFuture.wait();
	secondFuture.wait();

	// No more paint commands: the render-thread deadline must finish the motion.
	bool completed = false;
	const auto completionLimit = std::chrono::steady_clock::now() + std::chrono::seconds(3);
	while (!completed && std::chrono::steady_clock::now() < completionLimit) {
		std::promise<bool> result;
		auto future = result.get_future();
		ePtr<SelectionProbeDC> completionProbe = new SelectionProbeDC([&]() {
			result.set_value(!dc->selectionDeadline());
		});
		submitProbe(completionProbe);
		completed = future.get();
		if (!completed)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	assert(completed);

	std::promise<void> thirdSeen, continueThird, flushed;
	auto thirdFuture = thirdSeen.get_future();
	auto continueThirdFuture = continueThird.get_future();
	auto flushedFuture = flushed.get_future();
	ePtr<SelectionProbeDC> thirdProbe = new SelectionProbeDC([&]() {
		assert(dc->selectionDeadline());
		thirdSeen.set_value();
		continueThirdFuture.wait();
	});
	ePtr<SelectionProbeDC> flushProbe = new SelectionProbeDC([&]() {
		assert(!dc->selectionDeadline());
		flushed.set_value();
	});
	gSelectionMotionSpec third = second;
	third.from = second.to;
	third.to = second.from;
	painter.sendListboxSelection(&third);
	painter.blit(source, ePoint(0, 4));
	painter.flush();
	submitProbe(thirdProbe);
	thirdFuture.wait();
	painter.flush();
	submitProbe(flushProbe);
	continueThird.set_value();
	flushedFuture.wait();

	std::promise<void> fourthSeen, continueFourth, interrupted;
	auto fourthFuture = fourthSeen.get_future();
	auto continueFourthFuture = continueFourth.get_future();
	auto interruptedFuture = interrupted.get_future();
	ePtr<SelectionProbeDC> fourthProbe = new SelectionProbeDC([&]() {
		assert(dc->selectionDeadline());
		fourthSeen.set_value();
		continueFourthFuture.wait();
	});
	ePtr<SelectionProbeDC> interruptProbe = new SelectionProbeDC([&]() {
		assert(!dc->selectionDeadline());
		interrupted.set_value();
	});
	gSelectionMotionSpec fourth = third;
	fourth.from = third.to;
	fourth.to = second.to;
	painter.sendListboxSelection(&fourth);
	painter.blit(source, ePoint(0, 8));
	painter.flush();
	submitProbe(fourthProbe);
	fourthFuture.wait();
	painter.setForegroundColor(gRGB(0, 255, 0));
	painter.fill(eRect(10, 10, 1, 1));
	painter.flush();
	submitProbe(interruptProbe);
	continueFourth.set_value();
	interruptedFuture.wait();

	gSelectionMotion::setListboxMode(0);
	painter.resetClip(gRegion());
	painter.clear();
	painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
	painter.sendListboxSelection(&first);
	painter.blit(source, ePoint(0, 4));
	painter.flush();
	std::promise<void> disabledSeen;
	auto disabledFuture = disabledSeen.get_future();
	ePtr<SelectionProbeDC> disabledProbe = new SelectionProbeDC([&]() {
		assert(!dc->selectionDeadline());
		disabledSeen.set_value();
	});
	submitProbe(disabledProbe);
	disabledFuture.wait();

	gSelectionMotion::setListboxMode(1);
	std::promise<void> activeSeen, releaseActive;
	auto activeFuture = activeSeen.get_future();
	auto releaseActiveFuture = releaseActive.get_future();
	ePtr<SelectionProbeDC> activeProbe = new SelectionProbeDC([&]() {
		assert(dc->selectionDeadline());
		activeSeen.set_value();
		releaseActiveFuture.wait();
	});
	painter.resetClip(gRegion());
	painter.clear();
	painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
	painter.sendListboxSelection(&first);
	painter.blit(source, ePoint(0, 4));
	painter.flush();
	submitProbe(activeProbe);
	activeFuture.wait();
	gSelectionMotion::setListboxMode(0);
	releaseActive.set_value();
	completed = false;
	const auto disableLimit = std::chrono::steady_clock::now() + std::chrono::seconds(3);
	while (!completed && std::chrono::steady_clock::now() < disableLimit) {
		std::promise<bool> result;
		auto future = result.get_future();
		ePtr<SelectionProbeDC> completionProbe = new SelectionProbeDC([&]() {
			result.set_value(!dc->selectionDeadline());
		});
		submitProbe(completionProbe);
		completed = future.get();
		if (!completed)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	assert(completed);
	gSelectionMotion::setListboxMode(1);
	gSelectionMotion::setSpeed(15);
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testSelectionAfterSoftwareDraw(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	assert(dc->setExperimentalGPUFill(false));
	assert(dc->setWindowFade(false));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	ePtr<gPixmap> source = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	for (int y = 0; y < 2; ++y) {
		auto *row = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(source->surface->data) +
			y * source->surface->stride);
		std::fill_n(row, 2, 0xffff0000);
	}
	rc.invoke([&]() {
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(0, 0, 16, 16));
		dc->exec(&clip);
		gOpcode blit = {};
		blit.opcode = gOpcode::blit;
		blit.parm.blit = new gOpcode::para::pblit;
		source->AddRef();
		blit.parm.blit->pixmap = source;
		blit.parm.blit->position = eRect(0, 0, 0, 0);
		blit.parm.blit->clip = eRect();
		blit.parm.blit->flags = 0;
		dc->exec(&blit);
		gOpcode flush = {};
		flush.opcode = gOpcode::flush;
		dc->exec(&flush);

		gOpcode selection = {};
		selection.opcode = gOpcode::sendListboxSelection;
		selection.parm.setListboxSelection = new gSelectionMotionSpec;
		selection.parm.setListboxSelection->from = eRect(0, 0, 2, 2);
		selection.parm.setListboxSelection->to = eRect(0, 4, 2, 2);
		selection.parm.setListboxSelection->bar.colors.push_back(gRGB(255, 0, 0));
		dc->exec(&selection);
		gOpcode color = {};
		color.opcode = gOpcode::setForegroundColorRGB;
		color.parm.setColorRGB = new gOpcode::para::psetColorRGB;
		color.parm.setColorRGB->color = gRGB(0, 255, 0);
		dc->exec(&color);
		gOpcode fill = {};
		fill.opcode = gOpcode::fill;
		fill.parm.fill = new gOpcode::para::pfillRect;
		fill.parm.fill->area = eRect(1, 1, 1, 1);
		dc->exec(&fill);
		dc->exec(&flush);
		window.checkColor(false, true);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testSoftwareDrawInTextureBatch(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	assert(dc->setExperimentalGPUFill(false));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> red = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	std::fill_n(static_cast<uint32_t *>(red->surface->data), 4, 0xffff0000);
	ePtr<gPixmap> transparent = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	std::fill_n(static_cast<uint32_t *>(transparent->surface->data), 4, 0);
	transparent->surface->transparent = true;
	rc.invoke([&]() {
		const auto *pixels = static_cast<const uint32_t *>(target->surface->data);
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(0, 0, 16, 16));
		dc->exec(&clip);
		auto blit = [&](gPixmap *pixmap, int x, int y, int flags, const eRect &blitClip) {
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			pixmap->AddRef();
			op.parm.blit->pixmap = pixmap;
			op.parm.blit->position = eRect(x, y, 0, 0);
			op.parm.blit->clip = blitClip;
			op.parm.blit->flags = flags;
			dc->exec(&op);
		};
		auto fill = [&](int x, int y) {
			gOpcode op = {};
			op.opcode = gOpcode::fill;
			op.parm.fill = new gOpcode::para::pfillRect;
			op.parm.fill->area = eRect(x, y, 1, 1);
			dc->exec(&op);
		};
		gOpcode flush = {};
		flush.opcode = gOpcode::flush;
		gOpcode color = {};
		color.opcode = gOpcode::setForegroundColorRGB;
		color.parm.setColorRGB = new gOpcode::para::psetColorRGB;
		color.parm.setColorRGB->color = gRGB(0, 255, 0);
		dc->exec(&color);

		blit(red, 0, 0, 0, eRect());
		assert(dc->textureBlitCount() == 1 && pixels[0] == 0);
		// A fill replaces its pixels, so nothing is read back for it.
		fill(8, 8);
		assert(pixels[0] == 0 && pixels[8 * 16 + 8] == 0xff00ff00);
		// A blended blit reads back its own clip only.
		blit(transparent, 0, 0, gPixmap::blitAlphaBlend, eRect(0, 0, 1, 1));
		assert(dc->textureBlitCount() == 1 && pixels[0] == 0xffff0000 && pixels[1] == 0);
		// The next GPU draw joins the same batch, over the pixel the CPU filled.
		blit(transparent, 8, 8, gPixmap::blitAlphaTest, eRect());
		assert(dc->textureBlitCount() == 2);
		dc->exec(&flush);
		window.checkColor(true);
		assert(pixels[1] == 0);

		// The fade ends on the retained scene, so it reads nothing back either.
		gOpcode show = {};
		show.opcode = gOpcode::sendShow;
		show.parm.setShowHideInfo = new gOpcode::para::psetShowHideInfo;
		dc->exec(&show);
		fill(1, 1);
		dc->exec(&flush);
		assert(dc->windowFadeCount() == 1 && dc->isPresentingEGL());
		window.checkColor(false, true);
		assert(pixels[1] == 0);

		assert(dc->syncForExternalAccess());
		assert(pixels[1] == 0xffff0000 && pixels[17] == 0xff00ff00 && pixels[8 * 16 + 8] == 0xff00ff00);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testFullScreenTextureOverwrite(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	assert(dc->setExperimentalStandardBlend(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> source = new gPixmap(eSize(16, 16), 32, gPixmap::accelNever);
	rc.invoke([&]() {
		auto *pixels = static_cast<uint32_t *>(target->surface->data);
		auto *sourcePixels = static_cast<uint32_t *>(source->surface->data);
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(0, 0, 16, 16));
		dc->exec(&clip);
		auto blit = [&](int flags, const eRect &blitClip) {
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			source->AddRef();
			op.parm.blit->pixmap = source;
			op.parm.blit->position = eRect(0, 0, 0, 0);
			op.parm.blit->clip = blitClip;
			op.parm.blit->flags = flags;
			dc->exec(&op);
		};
		std::fill(sourcePixels, sourcePixels + 16 * 16, 0xff123456);
		blit(0, eRect());
		assert(dc->syncForExternalAccess());
		assert(pixels[0] == 0xff123456 && pixels[255] == 0xff123456);
		pixels[0] = 0xffabcdef;
		std::fill(sourcePixels, sourcePixels + 16 * 16, 0xff789abc);
		blit(0, eRect());
		assert(pixels[0] == 0xffabcdef);
		assert(dc->syncForExternalAccess());
		assert(pixels[0] == 0xff789abc && pixels[255] == 0xff789abc);
		std::fill(sourcePixels, sourcePixels + 16 * 16, 0xfffedcba);
		blit(0, eRect());
		gOpcode flush = {};
		flush.opcode = gOpcode::flush;
		dc->exec(&flush);
		assert(dc->textureBlitCount() == 3 && dc->isPresentingEGL());
		// A retained flush leaves the CPU readback pending, so sync before reading the CPU surface.
		assert(dc->syncForExternalAccess());
		assert(pixels[0] == 0xfffedcba && pixels[255] == 0xfffedcba);

		pixels[255] = 0xffabcdef;
		std::fill(sourcePixels, sourcePixels + 16 * 16, 0xff123456);
		blit(0, eRect(0, 0, 15, 16));
		source->surface->transparent = true;
		std::fill(sourcePixels, sourcePixels + 16 * 16, 0);
		blit(gPixmap::blitAlphaTest, eRect());
		assert(dc->syncForExternalAccess());
		assert(pixels[0] == 0xff123456 && pixels[255] == 0xffabcdef);

		pixels[0] = 0xff102030;
		pixels[255] = 0xff405060;
		blit(gPixmap::blitAlphaTest, eRect());
		assert(dc->syncForExternalAccess());
		assert(pixels[0] == 0xff102030 && pixels[255] == 0xff405060);

		pixels[0] = 0xff708090;
		pixels[255] = 0xffa0b0c0;
		// A blended blit with no pending batch is drawn by the CPU right away.
		blit(gPixmap::blitAlphaBlend, eRect());
		assert(pixels[0] == 0xff708090 && pixels[255] == 0xffa0b0c0);
		assert(dc->textureBlitCount() == 6);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testExplicitTextureClip(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> source = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	auto *sourcePixels = static_cast<uint32_t *>(source->surface->data);
	sourcePixels[0] = 0xff102030;
	sourcePixels[1] = 0xff405060;
	sourcePixels[2] = 0xff708090;
	sourcePixels[3] = 0xffa0b0c0;
	rc.invoke([&]() {
		auto *pixels = static_cast<uint32_t *>(target->surface->data);
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(0, 0, 3, 16)) | gRegion(eRect(4, 0, 1, 16));
		dc->exec(&clip);

		gOpcode offset = {};
		offset.opcode = gOpcode::setOffset;
		offset.parm.setOffset = new gOpcode::para::psetOffset;
		offset.parm.setOffset->value = ePoint(1, 2);
		offset.parm.setOffset->rel = 0;
		dc->exec(&offset);

		auto blit = [&](int x, const eRect &blitClip) {
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			source->AddRef();
			op.parm.blit->pixmap = source;
			op.parm.blit->position = eRect(x, 0, 0, 0);
			op.parm.blit->clip = blitClip;
			op.parm.blit->flags = 0;
			dc->exec(&op);
		};
		blit(0, eRect(1, 0, 1, 2));
		blit(3, eRect(3, 1, 2, 1));
		assert(dc->textureBlitCount() == 2);
		assert(pixels[2 * 16 + 2] == 0 && pixels[3 * 16 + 4] == 0);
		blit(6, eRect(9, 0, 1, 1));
		blit(0, eRect(0, 0, 0, 2));
		assert(dc->textureBlitCount() == 2 && pixels[2 * 16 + 2] == 0);
		assert(dc->syncForExternalAccess());
		assert(pixels[2 * 16 + 1] == 0 && pixels[2 * 16 + 2] == sourcePixels[1]);
		assert(pixels[3 * 16 + 2] == sourcePixels[3]);
		assert(pixels[2 * 16 + 4] == 0 && pixels[3 * 16 + 4] == sourcePixels[2]);
		assert(pixels[3 * 16 + 5] == 0);
		assert(pixels[2 * 16 + 7] == 0);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testOpaqueTextureFlags(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> source = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	auto *sourcePixels = static_cast<uint32_t *>(source->surface->data);
	sourcePixels[0] = 0x00102030;
	sourcePixels[1] = 0x01405060;
	sourcePixels[2] = 0x7f708090;
	sourcePixels[3] = 0xffa0b0c0;
	rc.invoke([&]() {
		auto *pixels = static_cast<uint32_t *>(target->surface->data);
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(0, 0, 16, 16));
		dc->exec(&clip);

		auto blit = [&](int x, int flags, const eSize &size) {
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			source->AddRef();
			op.parm.blit->pixmap = source;
			op.parm.blit->position = eRect(ePoint(x, 0), size);
			op.parm.blit->clip = eRect();
			op.parm.blit->flags = flags;
			dc->exec(&op);
		};
		source->surface->transparent = false;
		blit(0, gPixmap::blitAlphaTest, eSize());
		blit(3, gPixmap::blitAlphaBlend, eSize());
		blit(6, gPixmap::blitAlphaTest | gPixmap::blitAlphaBlend, eSize());
		assert(dc->textureBlitCount() == 3);
		assert(pixels[1] == 0 && pixels[4] == 0 && pixels[7] == 0);
		assert(dc->syncForExternalAccess());
		assert(pixels[0] == sourcePixels[0] && pixels[1] == sourcePixels[1]);
		assert(pixels[3] == sourcePixels[0] && pixels[4] == sourcePixels[1]);
		assert(pixels[6] == sourcePixels[0] && pixels[7] == sourcePixels[1]);

		source->surface->transparent = true;
		pixels[9] = 0xffabcdef;
		pixels[12] = 0xffabcdef;
		pixels[14] = 0xffabcdef;
		blit(9, gPixmap::blitAlphaTest, eSize());
		blit(12, gPixmap::blitAlphaTest | gPixmap::blitAlphaBlend, eSize());
		assert(dc->textureBlitCount() == 5 && pixels[9] == 0xffabcdef);
		blit(14, gPixmap::blitAlphaBlend, eSize());
		assert(dc->textureBlitCount() == 5 && pixels[14] == 0xffabcdef);
		assert(pixels[9] == 0xffabcdef && pixels[10] == sourcePixels[1]);
		assert(pixels[16 + 9] == sourcePixels[2] && pixels[16 + 10] == sourcePixels[3]);
		assert(pixels[12] == 0xffabcdef && pixels[13] == sourcePixels[1]);
		source->surface->transparent = false;
		blit(13, gPixmap::blitAlphaTest | gPixmap::blitScale, eSize(3, 3));
		assert(dc->textureBlitCount() == 5);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void softwareReferenceBlit(gDC &dc, gPixmap *source, const eRect &position, const gRegion &clip, int flags)
{
	dc.getClip() = clip;
	gOpcode op = {};
	op.opcode = gOpcode::blit;
	op.parm.blit = new gOpcode::para::pblit;
	source->AddRef();
	op.parm.blit->pixmap = source;
	op.parm.blit->position = position;
	op.parm.blit->clip = eRect();
	op.parm.blit->flags = flags;
	dc.exec(&op);
}

void testAlignedTextureBlits(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(setenv("E2EGL_EXACT_BLEND", "invalid", 1) == 0);
	assert(!gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true) && !dc);
	assert(setenv("E2EGL_EXACT_BLEND", "1", 1) == 0);
	assert(setenv("E2EGL_STANDARD_BLEND", "1", 1) == 0);
	assert(!gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true) && !dc);
	assert(unsetenv("E2EGL_STANDARD_BLEND") == 0);
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(unsetenv("E2EGL_EXACT_BLEND") == 0);
	assert(dc->setExperimentalTextureScene(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(!dc->setExperimentalExactBlend(false));
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> expected = new gPixmap(eSize(16, 16), 32, gPixmap::accelNever);
	ePtr<gDC> referenceDC = new gDC(expected);
	ePtr<gPixmap> source = new gPixmap(eSize(2, 2), 32, gPixmap::accelNever);
	auto *sourcePixels = static_cast<uint32_t *>(source->surface->data);
	sourcePixels[0] = 0x00102030;
	sourcePixels[1] = 0x01405060;
	sourcePixels[2] = 0x7f708090;
	sourcePixels[3] = 0xffa0b0c0;
	source->surface->transparent = true;
	rc.invoke([&]() {
		auto *pixels = static_cast<uint32_t *>(target->surface->data);
		auto *reference = static_cast<uint32_t *>(expected->surface->data);
		std::fill(pixels, pixels + 16 * 16, 0xff112233);
		std::fill(reference, reference + 16 * 16, 0xff112233);
		const gRegion whole(eRect(0, 0, 16, 16));
		const ePoint offsetValue(1, 1);
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = whole;
		dc->exec(&clip);
		gOpcode offset = {};
		offset.opcode = gOpcode::setOffset;
		offset.parm.setOffset = new gOpcode::para::psetOffset;
		offset.parm.setOffset->value = offsetValue;
		offset.parm.setOffset->rel = 0;
		dc->exec(&offset);

		auto blit = [&](const eRect &position, const eRect &blitClip, int flags) {
			eRect refPosition = position;
			refPosition.moveBy(offsetValue);
			gRegion refClip = whole;
			if (blitClip.valid()) {
				eRect movedClip = blitClip;
				movedClip.moveBy(offsetValue);
				refClip &= movedClip;
			}
			softwareReferenceBlit(*referenceDC, source, refPosition, refClip, flags);
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			source->AddRef();
			op.parm.blit->pixmap = source;
			op.parm.blit->position = position;
			op.parm.blit->clip = blitClip;
			op.parm.blit->flags = flags;
			dc->exec(&op);
		};
		const int alpha = gPixmap::blitAlphaTest;
		blit(eRect(0, 0, 5, 5), eRect(1, 0, 3, 5),
			alpha | gPixmap::blitHAlignCenter | gPixmap::blitVAlignCenter);
		blit(eRect(6, 0, 4, 4), eRect(), alpha | gPixmap::blitHAlignRight | gPixmap::blitVAlignBottom);
		blit(eRect(0, 6, 1, 1), eRect(), alpha | gPixmap::blitHAlignCenter | gPixmap::blitVAlignCenter);
		blit(eRect(4, 6, 0, 0), eRect(), alpha | gPixmap::blitHAlignCenter | gPixmap::blitVAlignCenter);
		blit(eRect(ePoint(8, 6), eSize()), eRect(), alpha | gPixmap::blitHAlignRight | gPixmap::blitVAlignBottom);
		blit(eRect(12, 6, 2, 2), eRect(), alpha | gPixmap::blitScale | gPixmap::blitKeepAspectRatio |
			gPixmap::blitHAlignRight | gPixmap::blitVAlignBottom);
		blit(eRect(6, 10, 4, 4), eRect(), alpha | gPixmap::blitKeepAspectRatio |
			gPixmap::blitHAlignCenter | gPixmap::blitHAlignRight |
			gPixmap::blitVAlignCenter | gPixmap::blitVAlignBottom);
		assert(dc->textureBlitCount() == 7);
		assert(dc->syncForExternalAccess());
		for (int i = 0; i < 16 * 16; ++i)
			assert(pixels[i] == reference[i]);
		blit(eRect(0, 10, 3, 3), eRect(), alpha | gPixmap::blitScale);
		assert(dc->textureBlitCount() == 7);
		for (int i = 0; i < 16 * 16; ++i)
			assert(pixels[i] == reference[i]);

		blit(eRect(0, 12, 2, 2), eRect(), alpha);
		assert(dc->textureBlitCount() == 8);
		blit(eRect(4, 12, 2, 2), eRect(4, 12, 2, 2), gPixmap::blitAlphaBlend);
		const auto blendedCount = dc->textureBlitCount();
		GLint precisionRange[2] = {}, precision = 0;
		glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, precisionRange, &precision);
		assert(glGetError() == GL_NO_ERROR);
		assert(blendedCount == (precision >= 23 ? 9 : 8));
		sourcePixels[1] = 0x80405060;
		blit(eRect(8, 12, 2, 2), eRect(), gPixmap::blitAlphaBlend);
		assert(dc->textureBlitCount() == blendedCount + (precision >= 23 ? 1 : 0));
		assert(dc->syncForExternalAccess());
		for (int i = 0; i < 16 * 16; ++i)
			assert(pixels[i] == reference[i]);
		blit(eRect(11, 11, 3, 3), eRect(), gPixmap::blitAlphaBlend | gPixmap::blitScale);
		assert(dc->textureBlitCount() == blendedCount + (precision >= 23 ? 1 : 0));
		for (int i = 0; i < 16 * 16; ++i)
			assert(pixels[i] == reference[i]);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testStandardTextureBlend(gRC &rc)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(setenv("E2EGL_STANDARD_BLEND", "invalid", 1) == 0);
	assert(!gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true) && !dc);
	assert(setenv("E2EGL_STANDARD_BLEND", "1", 1) == 0);
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(unsetenv("E2EGL_STANDARD_BLEND") == 0);
	assert(dc->setExperimentalTextureScene(true));
	assert(!dc->setExperimentalExactBlend(true));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(!dc->setExperimentalStandardBlend(false));
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> source = new gPixmap(eSize(2, 1), 32, gPixmap::accelNever);
	auto *sourcePixels = static_cast<uint32_t *>(source->surface->data);
	sourcePixels[0] = 0x00112233;
	sourcePixels[1] = 0xffabcdef;
	source->surface->transparent = true;
	rc.invoke([&]() {
		auto *pixels = static_cast<uint32_t *>(target->surface->data);
		std::fill(pixels, pixels + 16 * 16, 0xff203040);
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = gRegion(eRect(0, 0, 16, 16));
		dc->exec(&clip);
		auto blit = [&](int x, int flags) {
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			source->AddRef();
			op.parm.blit->pixmap = source;
			op.parm.blit->position = eRect(x, 0, 0, 0);
			op.parm.blit->clip = eRect();
			op.parm.blit->flags = flags;
			dc->exec(&op);
		};
		// Blending must not start a batch, only join one that is pending.
		blit(0, gPixmap::blitAlphaBlend);
		assert(dc->textureBlitCount() == 0);
		assert(pixels[0] == 0xff203040 && pixels[1] != 0xff203040);
		blit(4, 0);
		assert(dc->textureBlitCount() == 1 && pixels[4] == 0xff203040);
		blit(8, gPixmap::blitAlphaBlend);
		assert(dc->textureBlitCount() == 2 && pixels[9] == 0xff203040);
		assert(dc->syncForExternalAccess());
		assert(pixels[4] == 0x00112233 && pixels[5] == 0xffabcdef);
		assert(pixels[8] == 0xff203040 && pixels[9] == 0xffabcdef);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testWindowFade(gRC &rc, bool enabled)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(setenv("E2EGL_WINDOW_FADE", "invalid", 1) == 0);
	assert(!gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true) && !dc);
	assert((enabled ? unsetenv("E2EGL_WINDOW_FADE") : setenv("E2EGL_WINDOW_FADE", "0", 1)) == 0);
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(unsetenv("E2EGL_WINDOW_FADE") == 0);
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(!dc->setWindowFade(true));
	auto show = [&](const gRGB &color) {
		gPainter painter(dc);
		painter.sendShow(ePoint(0, 0), eSize(16, 16));
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(color);
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	};
	const std::uint64_t step = enabled ? 1 : 0;
	// Only the second call has a previous frame to fade from.
	show(gRGB(255, 0, 0));
	show(gRGB(0, 0, 255));
	rc.invoke([&]() {
		assert(dc->windowFadeCount() == step && dc->isPresentingEGL());
		window.checkColor(false);
		gOpcode op = {};
		op.opcode = gOpcode::flush;
		dc->exec(&op);
		gOpcode hide = {};
		hide.opcode = gOpcode::sendHide;
		hide.parm.setShowHideInfo = new gOpcode::para::psetShowHideInfo;
		dc->exec(&hide);
		// The flush after a spinner command leaves the fade pending.
		op.opcode = gOpcode::disableSpinner;
		dc->exec(&op);
		op.opcode = gOpcode::flush;
		dc->exec(&op);
		assert(dc->windowFadeCount() == step);
		dc->exec(&op);
		assert(dc->windowFadeCount() == 2 * step);
	});
	{
		eWidgetDesktop desktop(eSize(16, 16));
		desktop.setDC(dc);
		eWindow root(&desktop);
		root.setFlag(eWindow::wfNoBorder);
		root.setBackgroundColor(gRGB(255, 0, 0));
		root.resize(eSize(16, 16));
		desktop.paint();
		root.show();
		desktop.paint();
		// Showing a visible window again changes nothing on screen.
		root.show();
		root.invalidate();
		desktop.paint();
		root.setAnimationMode(0);
		root.hide();
		desktop.paint();
		root.setAnimationMode(0x11);
		root.show();
		desktop.paint();
		rc.invoke([&]() {
			assert(dc->windowFadeCount() == 4 * step && dc->isPresentingEGL());
			window.checkColor(true);
		});
	}
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testIndexedTextureBlits(gRC &rc, bool exactBlend)
{
	gAccel accel;
	gEGLTrialStopSignal signal;
	assert(signal.init());
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createDirectSoftwareDC(eSize(16, 16), signal, dc, true));
	assert(dc->setExperimentalTextureScene(true));
	assert(dc->setExperimentalExactBlend(exactBlend));
	X11TestWindow window;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	ePtr<gPixmap> target;
	assert(dc->getPixmap(target) == 0);
	ePtr<gPixmap> expected = new gPixmap(eSize(16, 16), 32, gPixmap::accelNever);
	ePtr<gDC> referenceDC = new gDC(expected);
	ePtr<gPixmap> source = new gPixmap(eSize(3, 2), 8, gPixmap::accelNever);
	const uint8_t indices[] = {0, 1, 2, 3, 4, 255};
	std::memcpy(source->surface->data, indices, sizeof(indices));
	gRGB *palette = new gRGB[4]{gRGB(0x10, 0x20, 0x30, 255), gRGB(0x40, 0x50, 0x60, 128),
		gRGB(0x70, 0x80, 0x90, 127), gRGB(0xa0, 0xb0, 0xc0, 0)};
	source->surface->clut.data = palette;
	source->surface->clut.colors = 4;
	source->surface->transparent = true;
	rc.invoke([&]() {
		auto *pixels = static_cast<uint32_t *>(target->surface->data);
		auto *reference = static_cast<uint32_t *>(expected->surface->data);
		std::fill(pixels, pixels + 16 * 16, 0xff112233);
		std::fill(reference, reference + 16 * 16, 0xff112233);
		const gRegion whole(eRect(0, 0, 16, 16));
		gOpcode clip = {};
		clip.opcode = gOpcode::setClip;
		clip.parm.clip = new gOpcode::para::psetClip;
		clip.parm.clip->region = whole;
		dc->exec(&clip);

		auto blit = [&](int x, int y, const eRect &blitClip, int flags) {
			const eRect position(x, y, 0, 0);
			gRegion refClip = whole;
			if (blitClip.valid())
				refClip &= blitClip;
			softwareReferenceBlit(*referenceDC, source, position, refClip, flags);
			gOpcode op = {};
			op.opcode = gOpcode::blit;
			op.parm.blit = new gOpcode::para::pblit;
			source->AddRef();
			op.parm.blit->pixmap = source;
			op.parm.blit->position = position;
			op.parm.blit->clip = blitClip;
			op.parm.blit->flags = flags;
			dc->exec(&op);
		};
		blit(1, 1, eRect(), gPixmap::blitAlphaTest);
		blit(5, 1, eRect(6, 1, 2, 2), 0);
		source->surface->clut.colors = 2;
		blit(9, 1, eRect(), gPixmap::blitAlphaTest | gPixmap::blitAlphaBlend);
		source->surface->clut.colors = 0;
		blit(1, 5, eRect(), gPixmap::blitAlphaTest);
		source->surface->clut.data = nullptr;
		blit(5, 5, eRect(), gPixmap::blitAlphaTest);
		source->surface->clut.data = palette;
		source->surface->clut.colors = 4;
		source->surface->transparent = false;
		blit(9, 5, eRect(), gPixmap::blitAlphaBlend);
		assert(dc->textureBlitCount() == 6);
		source->surface->transparent = true;
		blit(1, 9, eRect(), gPixmap::blitAlphaBlend);
		blit(5, 9, eRect(6, 9, 2, 2), gPixmap::blitAlphaBlend);
		source->surface->clut.colors = 2;
		blit(9, 9, eRect(), gPixmap::blitAlphaBlend);
		source->surface->clut.colors = 0;
		blit(1, 12, eRect(), gPixmap::blitAlphaBlend);
		source->surface->clut.data = nullptr;
		blit(5, 12, eRect(), gPixmap::blitAlphaBlend);
		source->surface->clut.data = palette;
		source->surface->clut.colors = 4;
		GLint range[2] = {}, precision = 0;
		glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, range, &precision);
		const std::uint64_t expectedCount = 6 + (exactBlend && precision >= 23 ? 5 : 0);
		assert(dc->textureBlitCount() == expectedCount);
		gOpcode flush = {};
		flush.opcode = gOpcode::flush;
		dc->exec(&flush);
		assert(dc->syncForExternalAccess());
		for (int i = 0; i < 16 * 16; ++i)
			assert(pixels[i] == reference[i]);

		gUnmanagedSurface aliasSurface(2, 2, 8);
		aliasSurface.data = pixels;
		aliasSurface.transparent = false;
		ePtr<gPixmap> alias = new gPixmap(&aliasSurface);
		const eRect aliasPosition(12, 12, 0, 0);
		softwareReferenceBlit(*referenceDC, alias, aliasPosition, whole, 0);
		gOpcode op = {};
		op.opcode = gOpcode::blit;
		op.parm.blit = new gOpcode::para::pblit;
		alias->AddRef();
		op.parm.blit->pixmap = alias;
		op.parm.blit->position = aliasPosition;
		op.parm.blit->clip = eRect();
		op.parm.blit->flags = 0;
		dc->exec(&op);
		assert(dc->textureBlitCount() == expectedCount);
		for (int i = 0; i < 16 * 16; ++i)
			assert(pixels[i] == reference[i]);

		uint8_t paletteIndices[] = {0, 0, 0, 0};
		gUnmanagedSurface paletteAliasSurface(2, 2, 8);
		paletteAliasSurface.data = paletteIndices;
		paletteAliasSurface.clut.data = reinterpret_cast<gRGB *>(pixels);
		paletteAliasSurface.clut.colors = 1;
		paletteAliasSurface.transparent = false;
		ePtr<gPixmap> paletteAlias = new gPixmap(&paletteAliasSurface);
		const eRect palettePosition(12, 9, 0, 0);
		softwareReferenceBlit(*referenceDC, paletteAlias, palettePosition, whole, 0);
		gOpcode paletteOp = {};
		paletteOp.opcode = gOpcode::blit;
		paletteOp.parm.blit = new gOpcode::para::pblit;
		paletteAlias->AddRef();
		paletteOp.parm.blit->pixmap = paletteAlias;
		paletteOp.parm.blit->position = palettePosition;
		paletteOp.parm.blit->clip = eRect();
		paletteOp.parm.blit->flags = 0;
		dc->exec(&paletteOp);
		assert(dc->textureBlitCount() == expectedCount);
		for (int i = 0; i < 16 * 16; ++i)
			assert(pixels[i] == reference[i]);
	});
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
}

void testInitializedFramebufferWithEgl(gRC &rc)
{
	Display *anchor = XOpenDisplay(nullptr);
	assert(anchor);
	std::vector<uint32_t> pixels(16 * 16, 0);
	gUnmanagedSurface surface(16, 16, 32);
	surface.data = pixels.data();
	ePtr<gPixmap> pixmap = new gPixmap(&surface);
	X11TestWindow window;
	testEglWithRetainedFramebuffer(rc, pixmap, window);
	testVisualTeletextWrapper(rc, pixmap, pixels, true);
	testScaledSoftwareResolution(rc);
	testExperimentalGPUFill(rc);
	testExperimentalTextureScene(rc);
	gSelectionMotion::setListboxMode(1);
	testSelectionRenderDispatch(rc);
	testSelectionAfterSoftwareDraw(rc);
	gSelectionMotion::setListboxMode(0);
	testSoftwareDrawInTextureBatch(rc);
	testFullScreenTextureOverwrite(rc);
	testExplicitTextureClip(rc);
	testOpaqueTextureFlags(rc);
	testAlignedTextureBlits(rc);
	testStandardTextureBlend(rc);
	testWindowFade(rc, true);
	testWindowFade(rc, false);
	testIndexedTextureBlits(rc, false);
	testIndexedTextureBlits(rc, true);
	{
		eSize size;
		assert(getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(720, 576));
		ePtr<gEGLDC> dc;
		assert(!gAccel::getInstance());
		assert(!gEGLDC::createSoftwareDC(size, dc) && !dc);
		gAccel accel;
		assert(!gEGLDC::createSoftwareDC(eSize(0, 1), dc) && !dc);
		assert(!gEGLDC::createSoftwareDC(eSize(1, -1), dc) && !dc);
		assert(!gEGLDC::createSoftwareDC(eSize(std::numeric_limits<int>::max(), 1), dc) && !dc);
		assert(!gEGLDC::createSoftwareDC(eSize(4, std::numeric_limits<int>::max()), dc) && !dc);
		assert(gEGLDC::createSoftwareDC(size, dc));
		ePtr<gPixmap> owned;
		assert(dc->getPixmap(owned) == 0 && owned->size() == size);
		assert(owned->surface->bpp == 32 && owned->surface->stride == size.width() * 4);
		assert(!owned->surface->data_phys);
		const unsigned char *buffer = static_cast<const unsigned char *>(owned->surface->data);
		assert(std::all_of(buffer, buffer + owned->surface->stride * size.height(),
			[](unsigned char value) { return value == 0; }));
		gEGLDC *original = dc;
		assert(!gEGLDC::createSoftwareDC(eSize(-1, 1), dc) && dc.operator->() == original);
		ePtr<gMainDC> current;
		assert(gMainDC::getInstance(current) == -1);
		X11TestWindow ownedWindow;
		assert(dc->startAsMain(rc, ownedWindow) == gEGLDC::MainStartResult::selected);
		{
			gPainter painter(dc);
			painter.resetClip(gRegion(eRect(0, 0, size.width(), size.height())));
			painter.setForegroundColor(gRGB(255, 0, 0));
			painter.fill(eRect(0, 0, size.width(), size.height()));
			painter.flush();
		}
		rc.invoke([&]() { assert(dc->isPresentingEGL()); ownedWindow.checkColor(true); });
		assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
		assert(gMainDC::getInstance(current) == -1);
		owned = nullptr;
		dc = nullptr;
		assert(testFramebufferIsLive());
		std::fprintf(stderr, "[EGL test] owned framebuffer-sized software surface passed\n");
	}
	XCloseDisplay(anchor);
}

void testOwnedSurfaceWithInitializedAccelerator(gRC &rc)
{
	assert(gAccel::getInstance() && testFramebufferIsLive());
	Display *anchor = XOpenDisplay(nullptr);
	assert(anchor);
	eSize size;
	assert(getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(720, 576));
	ePtr<gEGLDC> dc;
	assert(gEGLDC::createSoftwareDC(size, dc));
	X11TestWindow window;
	ePtr<gMainDC> current;
	assert(dc->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(gMainDC::getInstance(current) == 0 && current.operator->() == dc.operator->());
	current = nullptr;
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, size.width(), size.height())));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, size.width(), size.height()));
		painter.flush();
	}
	rc.invoke([&]() { assert(dc->isPresentingEGL()); window.checkColor(true); });
	window.suspendFailures = 1;
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::cleanupPending);
	assert(gAccel::getInstance() && testFramebufferIsLive() && !window.allowsFramebufferFallback());
	assert(gMainDC::getInstance(current) == 0 && current.operator->() == dc.operator->());
	current = nullptr;
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	assert(gMainDC::getInstance(current) == -1);
	dc = nullptr;
	assert(gAccel::getInstance() && testFramebufferIsLive());
	XCloseDisplay(anchor);
}

void testSupervisedFramebufferPreparation(bool available)
{
	assert(gAccel::getInstance() && testFramebufferIsLive() == available && !gRC::getInstance());
	int sockets[2], acknowledgment[2];
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
	assert(pipe(acknowledgment) == 0);
	gEGLTrialChannel channel;
	gEGLTrialStopSignal stopSignal;
	assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
	gEGLTrialNotifier notifier(channel, stopSignal);
	ePtr<gEGLDC> dc;
	if (!available) {
		assert(!createIsolatedEGLFramebufferTrialDC(notifier, dc) && !dc);
		assert(gEGLDC::createSupervisedSoftwareDC(eSize(1, 1), notifier, dc));
		gEGLDC *original = dc;
		assert(!createIsolatedEGLFramebufferTrialDC(notifier, dc) && dc.operator->() == original);
		dc = nullptr;
	} else {
		for (int height : {576, 480}) {
			assert(testResizeFramebufferAutoInit(720, height));
			assert(createIsolatedEGLFramebufferTrialDC(notifier, dc));
			ePtr<gPixmap> pixmap;
			assert(dc->getPixmap(pixmap) == 0 && pixmap->size() == eSize(720, height));
			pixmap = nullptr;
			dc = nullptr;
		}
		assert(setenv("E2EGL_NATIVE_FULLHD", "1", 1) == 0);
		assert(unsetenv("E2EGL_SCALE_SOFTWARE_RESOLUTION") == 0);
		assert(!createIsolatedEGLFramebufferTrialDC(notifier, dc) && !dc);
		assert(setenv("E2EGL_SCALE_SOFTWARE_RESOLUTION", "1", 1) == 0);
		assert(createIsolatedEGLFramebufferTrialDC(notifier, dc));
		ePtr<gPixmap> pixmap;
		assert(dc->getPixmap(pixmap) == 0 && pixmap->size() == eSize(1920, 1080));
		pixmap = nullptr;
		dc = nullptr;
		assert(setenv("E2EGL_NATIVE_FULLHD", "invalid", 1) == 0);
		assert(!createIsolatedEGLFramebufferTrialDC(notifier, dc) && !dc);
		assert(unsetenv("E2EGL_NATIVE_FULLHD") == 0);
		assert(unsetenv("E2EGL_SCALE_SOFTWARE_RESOLUTION") == 0);
		assert(testResizeFramebufferAutoInit(720, 576));
	}
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	channel.close();
	assert(close(sockets[0]) == 0 && close(acknowledgment[1]) == 0);
	std::fprintf(stderr, "[EGL test] supervised framebuffer preparation %s passed\n",
		available ? "dimensions" : "unavailable");
}

void testFramebufferTrialSelectionFailures(gRC &rc, bool framebufferAvailable)
{
	assert(testFramebufferIsLive() == framebufferAvailable);
	Display *anchor = XOpenDisplay(nullptr);
	assert(anchor);
	int sockets[2], acknowledgment[2];
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
	assert(pipe(acknowledgment) == 0);
	gEGLTrialChannel channel;
	gEGLTrialStopSignal stopSignal;
	assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
	gEGLTrialNotifier notifier(channel, stopSignal);
	ePtr<gEGLDC> dc;
	ePtr<gMainDC> current;
	if (!framebufferAvailable) {
		X11TestWindow window;
		assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, dc) == EGLFramebufferTrialStartResult::preparationFailed);
		assert(!dc && window.initCalls == 0);
	} else {
		{
			X11TestWindow window;
			assert(setenv("E2EGL_SCALE_SOFTWARE_RESOLUTION", "1", 1) == 0);
			assert(setenv("E2EGL_NATIVE_FULLHD", "1", 1) == 0);
			assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, dc) == EGLFramebufferTrialStartResult::selected);
			assert(window.requestedWidth == 1920 && window.requestedHeight == 1080);
			assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
			dc = nullptr;
			assert(unsetenv("E2EGL_NATIVE_FULLHD") == 0);
			assert(unsetenv("E2EGL_SCALE_SOFTWARE_RESOLUTION") == 0);
		}
		{
			X11TestWindow window;
			window.failInit = true;
			window.allowFallback = false;
			assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, dc) == EGLFramebufferTrialStartResult::failedStopped);
			assert(dc && !window.allowsFramebufferFallback() && !dc->usingFallback());
			assert(testFramebufferIsLive() && gMainDC::getInstance(current) == -1);
			dc = nullptr;
		}
		{
			X11TestWindow window;
			window.failInit = true;
			window.allowFallback = false;
			window.suspendFailures = 3;
			assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, dc) == EGLFramebufferTrialStartResult::cleanupPending);
			assert(dc && window.suspendCalls == 3 && !window.allowsFramebufferFallback());
			assert(testFramebufferIsLive() && gMainDC::getInstance(current) == -1);
			rc.invoke([&]() { assert(dc->stop()); });
			assert(!window.allowsFramebufferFallback());
			dc = nullptr;
		}
	}
	assert(gMainDC::getInstance(current) == -1);
	channel.close();
	assert(close(sockets[0]) == 0 && close(acknowledgment[1]) == 0);
	XCloseDisplay(anchor);
	std::fprintf(stderr, "[EGL test] framebuffer trial selection %s passed\n",
		framebufferAvailable ? "startup failures" : "preparation failure");
}

void testSupervisedOwnedSurfaceWithInitializedAccelerator(gRC &rc, bool rejectResolution)
{
	assert(gAccel::getInstance() && testFramebufferIsLive());
	Display *anchor = XOpenDisplay(nullptr);
	assert(anchor);
	int sockets[2], acknowledgment[2];
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
	assert(pipe(acknowledgment) == 0);
	gEGLTrialChannel channel;
	gEGLTrialStopSignal stopSignal;
	assert(channel.adopt(sockets[1], acknowledgment[0]) && stopSignal.init());
	gEGLTrialNotifier notifier(channel, stopSignal);
	eSize size;
	assert(getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(720, 576));
	ePtr<gEGLDC> dc;
	assert(!gEGLDC::createSupervisedSoftwareDC(eSize(0, 1), notifier, dc) && !dc);
	X11TestWindow window;
	assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, dc) == EGLFramebufferTrialStartResult::selected);
	ePtr<gPixmap> owned;
	assert(dc->getPixmap(owned) == 0 && owned->size() == size);
	owned = nullptr;
	gEGLDC *original = dc;
	assert(!createIsolatedEGLFramebufferTrialDC(notifier, dc) && dc.operator->() == original);
	assert(startIsolatedEGLFramebufferTrial(rc, window, notifier, dc) == EGLFramebufferTrialStartResult::outputNotEmpty);
	assert(dc.operator->() == original && window.initCalls == 1);
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == 0 && current.operator->() == dc.operator->());
	current = nullptr;
	ePtr<gEGLDC> competing;
	X11TestWindow competingWindow;
	assert(startIsolatedEGLFramebufferTrial(rc, competingWindow, notifier, competing) == EGLFramebufferTrialStartResult::mainPresent);
	assert(competing && competingWindow.initCalls == 0);
	competing = nullptr;
	unsigned char event = 0xff;
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == -1);
	assert(errno == EAGAIN || errno == EWOULDBLOCK);
	assert(channel.checkAcknowledgment() == gEGLTrialChannel::Acknowledgment::pending);
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, size.width(), size.height())));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, size.width(), size.height()));
		painter.flush();
	}
	rc.invoke([&]() { assert(dc->isPresentingEGL()); window.checkColor(true); });
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x01);
	assert(write(acknowledgment[1], "\x06", 1) == 1);
	assert(channel.checkAcknowledgment() == gEGLTrialChannel::Acknowledgment::acknowledged);
	rc.invoke([&]() {
		assert(dc->approveTeletextForTrial(channel) == gEGLDC::TeletextApproval::pending);
		assert(!dc->suspendForTeletext());
	});
	assert(send(sockets[0], "\x05", 1, 0) == 1);
	rc.invoke([&]() {
		assert(dc->approveTeletextForTrial(channel) == gEGLDC::TeletextApproval::approved);
	});
	if (rejectResolution) {
		dc->setResolution(720, 480, 32);
	} else {
		rc.invoke([&]() { glEnable(0); });
		{
			gPainter painter(dc);
			painter.flush();
		}
		rc.invoke([&]() { assert(dc->islocked() && !dc->isPresentingEGL()); });
	}
	assert(dc->islocked() && !dc->isPresentingEGL() && !dc->usingFallback());
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x00);
	assert(recv(sockets[0], &event, 1, MSG_DONTWAIT) == 1 && event == 0x02);
	assert(stopSignal.consume() && !notifier.notificationFailed());
	assert(gAccel::getInstance() && testFramebufferIsLive());
	window.suspendFailures = 1;
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::cleanupPending);
	assert(gMainDC::getInstance(current) == 0 && current.operator->() == dc.operator->());
	assert(gAccel::getInstance() && testFramebufferIsLive() && !window.allowsFramebufferFallback());
	current = nullptr;
	assert(dc->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	assert(gMainDC::getInstance(current) == -1);
	dc = nullptr;
	channel.close();
	assert(close(sockets[0]) == 0 && close(acknowledgment[1]) == 0);
	assert(gAccel::getInstance() && testFramebufferIsLive());
	XCloseDisplay(anchor);
	std::fprintf(stderr, "[EGL test] supervised owned surface %s failure passed\n",
		rejectResolution ? "resolution" : "presentation");
}

void testEglNative(gRC &rc, bool testWrapper)
{
	// Keep the X server from resetting between independently owned test windows.
	Display *anchor = XOpenDisplay(nullptr);
	assert(anchor);
	if (const char *scenario = std::getenv("E2EGL_TEST_SELECTED_STARTUP")) {
		testSupervisedStartup(rc, scenario, false);
		XCloseDisplay(anchor);
		return;
	}
	uint8_t pixel = 0;
	gRGB palette[] = {gRGB(255, 0, 0, 0), gRGB(0, 0, 255, 0)};
	gUnmanagedSurface surface(1, 1, 8);
	surface.data = &pixel;
	surface.clut.data = palette;
	surface.clut.colors = 2;
	gEGLPresenter presenter;
	X11TestWindow window;

	rc.invoke([&]() {
		gEGLContext foreign;
		assert(foreign.initPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(!presenter.startWindow(window, 16, 16));
		assert(window.initCalls == 0);
		assert(foreign.close());
		window.failInit = true;
		window.failSuspend = true;
		assert(!presenter.startWindow(window, 16, 16));
		assert(window.initCalls == 1 && window.suspendCalls == 1);
		assert(!presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(!presenter.startWindow(window, 16, 16));
	});
	assert(!presenter.stop());

	rc.invoke([&]() {
		assert(presenter.stop() && window.suspendCalls == 2);
		window.failInit = false;
		assert(presenter.startWindow(window, 16, 16));
		assert(presenter.present(surface));
		window.checkColor(true);
		pixel = 1;
		assert(presenter.present(surface));
		window.checkColor(false);

		window.failSuspend = true;
		assert(!presenter.stop());
		assert(eglGetCurrentContext() == EGL_NO_CONTEXT && gles::version == 0);
		assert(!presenter.present(surface));
		assert(!presenter.startWindow(window, 16, 16));
		assert(presenter.stop());
		assert(presenter.startWindow(window, 16, 16));
		assert(presenter.present(surface));
		window.checkColor(false);
		assert(presenter.stop());
		assert(window.initCalls == 3 && window.suspendCalls == 5);
	});

	gEGLFallbackPresenter handover;
	X11TestWindow fallbackWindow;
	bool failFallback = false;
	int fallbackCalls = 0;
	uint8_t visible = 0xff;
	auto fallback = [&](const gUnmanagedSurface &current) {
		assert(eglGetCurrentContext() == EGL_NO_CONTEXT);
		assert(gles::version == 0);
		++fallbackCalls;
		if (failFallback)
			return false;
		assert(current.data && current.bpp == 8 && current.stride == 1);
		visible = *static_cast<const uint8_t *>(current.data);
		return true;
	};

	rc.invoke([&]() {
		assert(!handover.present(surface));
		assert(!handover.startWindow(fallbackWindow, 16, 16, surface, {}));
		assert(!handover.startWindow(fallbackWindow, 0, 16, surface, fallback));
		gEGLContext foreign;
		assert(foreign.initPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(!handover.startWindow(fallbackWindow, 16, 16, surface, fallback));
		assert(fallbackWindow.initCalls == 0 && fallbackCalls == 0);
		assert(foreign.close());

		fallbackWindow.failInit = true;
		fallbackWindow.suspendFailures = 2;
		assert(!handover.startWindow(fallbackWindow, 16, 16, surface, fallback));
		assert(fallbackWindow.suspendCalls == 2 && fallbackCalls == 0);
		assert(!handover.usingFallback());
		assert(!handover.present(surface));
	});
	assert(!handover.retryFallback(surface));
	assert(!handover.stop());
	rc.invoke([&]() {
		failFallback = true;
		assert(!handover.retryFallback(surface));
		assert(fallbackWindow.suspendCalls == 3 && fallbackCalls == 1);
		assert(!handover.usingFallback());
		failFallback = false;
		pixel = 0;
		assert(handover.retryFallback(surface));
		assert(handover.usingFallback() && visible == 0 && fallbackCalls == 2);
		assert(!handover.startWindow(fallbackWindow, 16, 16, surface, fallback));
		pixel = 1;
		assert(handover.present(surface) && visible == 1 && fallbackCalls == 3);
		failFallback = true;
		assert(!handover.present(surface));
		assert(!handover.usingFallback() && fallbackCalls == 4);
		assert(!handover.present(surface));
		failFallback = false;
		assert(handover.retryFallback(surface) && fallbackCalls == 5);
		assert(handover.stop() && handover.stop());

		fallbackWindow.failInit = false;
		pixel = 0;
		assert(handover.startWindow(fallbackWindow, 16, 16, surface, fallback));
		assert(!handover.usingFallback());
		assert(handover.present(surface));
		fallbackWindow.checkColor(true);
		fallbackWindow.failSuspend = true;
		glEnable(0);
		assert(!handover.present(surface));
		assert(!handover.usingFallback() && fallbackCalls == 5);
		pixel = 1;
		assert(handover.retryFallback(surface));
		assert(handover.usingFallback() && visible == 1 && fallbackCalls == 6);
		assert(handover.stop());

		fallbackWindow.failInit = true;
		assert(handover.startWindow(fallbackWindow, 16, 16, surface, fallback));
		assert(handover.usingFallback() && fallbackCalls == 7);
		assert(handover.stop());
	});

	X11TestWindow unsafeWindow;
	gEGLFallbackPresenter unsafeHandover;
	rc.invoke([&]() {
		const int before = fallbackCalls;
		assert(unsafeHandover.startWindow(unsafeWindow, 16, 16, surface, fallback));
		bool notified = false;
		glEnable(0);
		assert(!unsafeHandover.present(surface, [&]() {
			notified = true;
			return false;
		}));
		assert(notified && !unsafeHandover.usingFallback() && fallbackCalls == before);
		assert(unsafeHandover.stop());
	});

	X11TestWindow ownershipWindow;
	gEGLFallbackPresenter ownershipHandover;
	rc.invoke([&]() {
		ownershipWindow.failInit = true;
		ownershipWindow.allowFallback = false;
		const int before = fallbackCalls;
		assert(!ownershipHandover.startWindow(ownershipWindow, 16, 16, surface, fallback));
		assert(ownershipWindow.suspendCalls == 1 && fallbackCalls == before);
		assert(!ownershipHandover.usingFallback());
		assert(!ownershipHandover.retryFallback(surface) && fallbackCalls == before);
		ownershipWindow.allowFallback = true;
		assert(ownershipHandover.retryFallback(surface));
		assert(ownershipHandover.usingFallback() && fallbackCalls == before + 1);
		assert(ownershipHandover.stop());
	});

	std::vector<uint32_t> pixels(16 * 16, 0);
	gUnmanagedSurface cpuSurface(16, 16, 32);
	cpuSurface.data = pixels.data();
	ePtr<gPixmap> pixmap = new gPixmap(&cpuSurface);
	{
		X11TestWindow window;
		testFramebufferRegistration(rc, pixmap, window);
	}
	{
		ePtr<gMainDC> mainDC;
		assert(gMainDC::getInstance(mainDC) == -1);
		ePtr<gEGLDC> eglMain = new gEGLDC(pixmap);
		X11TestWindow mainWindow;
		std::vector<bool> mainReadiness;
		assert(eglMain->setReadinessObserver([&](bool ready) { mainReadiness.push_back(ready); }));
		rc.invoke([&]() { assert(!eglMain->registerAsMain()); });
		mainWindow.failInit = true;
		rc.invoke([&]() {
			assert(!eglMain->startWindow(mainWindow, [](const gUnmanagedSurface &) { return false; }));
			assert(!eglMain->registerAsMain());
			assert(eglMain->stop());
			assert(eglMain->startWindow(mainWindow, [](const gUnmanagedSurface &) { return true; }));
			assert(eglMain->usingFallback() && !eglMain->registerAsMain());
			assert(eglMain->stop());
		});
		mainWindow.failInit = false;
		ePtr<TestMainDC> existing = new TestMainDC(pixmap);
		rc.invoke([&]() {
			assert(eglMain->startWindow(mainWindow, [](const gUnmanagedSurface &) { return false; }));
			assert(!eglMain->registerAsMain());
		});
		ePtr<gMainDC> current;
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == existing.operator->());
		assert(!eglMain->registerAsMain());
		current = nullptr;
		existing = nullptr;
		rc.invoke([&]() {
			assert(eglMain->registerAsMain());
			assert(!eglMain->registerAsMain());
			assert(!eglMain->unregisterAsMain());
		});
		assert(gMainDC::getInstance(mainDC) == 0 && mainDC.operator->() == eglMain.operator->());
		{
			ePtr<gEGLDC> other = new gEGLDC(pixmap);
		}
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == eglMain.operator->());
		current = nullptr;
		{
			eWidget root(nullptr);
			eWidgetDesktop desktop(eSize(16, 16));
			desktop.setDC(mainDC);
			root.resize(eSize(4, 4));
			root.setBackgroundColor(gRGB(255, 0, 0));
			desktop.addRootWidget(&root);
			root.show();
			desktop.paint();
			rc.invoke([&]() {
				assert(eglMain->isPresentingEGL());
				assert(mainReadiness.size() == 1 && mainReadiness[0]);
				mainWindow.checkColor(true);
			});
		}
		mainDC->setResolution(16, 16, 32);
		assert(!eglMain->islocked());
		mainDC->setResolution(32, 16, 32);
		assert(eglMain->islocked());
		assert(mainReadiness.size() == 2 && !mainReadiness[1]);
		mainWindow.failSuspend = true;
		rc.invoke([&]() {
			assert(!eglMain->stop());
			assert(!eglMain->unregisterAsMain());
		});
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == eglMain.operator->());
		current = nullptr;
		rc.invoke([&]() { assert(eglMain->stop()); });
		assert(!eglMain->unregisterAsMain());
		rc.invoke([&]() {
			assert(eglMain->unregisterAsMain());
			assert(!eglMain->unregisterAsMain());
		});
		assert(gMainDC::getInstance(current) == -1);
		ePtr<TestMainDC> successor = new TestMainDC(pixmap);
		mainDC = nullptr;
		eglMain = nullptr;
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == successor.operator->());
		current = nullptr;
		successor = nullptr;
		assert(gMainDC::getInstance(current) == -1);

		ePtr<gEGLDC> uncertain = new gEGLDC(pixmap);
		X11TestWindow uncertainWindow;
		X11TestWindow replacementWindow;
		rc.invoke([&]() {
			assert(uncertain->startWindow(uncertainWindow, [](const gUnmanagedSurface &) { return false; }));
			assert(uncertain->registerAsMain());
			uncertainWindow.allowFallback = false;
			assert(uncertain->stop());
			assert(!uncertain->unregisterAsMain());
			assert(!uncertain->startWindow(replacementWindow, [](const gUnmanagedSurface &) { return false; }));
			assert(replacementWindow.initCalls == 0);
		});
		assert(!uncertain->startWindow(uncertainWindow, [](const gUnmanagedSurface &) { return false; }));
		gEGLDC *uncertainRaw = uncertain;
		uncertain = nullptr;
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == uncertainRaw);
		current = nullptr;
		rc.invoke([&]() {
			uncertainWindow.allowFallback = true;
			assert(uncertainRaw->unregisterAsMain());
		});
		assert(gMainDC::getInstance(current) == -1);
	}
	{
		ePtr<gEGLDC> visual = new gEGLDC(pixmap);
		X11TestWindow visualWindow;
		visualWindow.allowFallback = false;
		int fallbackCalls = 0;
		auto fallback = [&](const gUnmanagedSurface &) {
			++fallbackCalls;
			return false;
		};
		rc.invoke([&]() {
			assert(visual->startWindow(visualWindow, fallback));
			assert(visual->registerAsMain());
		});
		{
			gPainter stale(visual);
			{
				gPainter painter(visual);
				painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
				painter.setForegroundColor(gRGB(255, 0, 0));
				painter.fill(eRect(0, 0, 16, 16));
				painter.flush();
			}
			rc.invoke([&]() {
				assert(visual->isPresentingEGL());
				visualWindow.checkColor(true);
				assert(visual->stop());
				assert(!visualWindow.allowsFramebufferFallback());
				assert(!visual->unregisterAsMain());

				Display *external = XOpenDisplay(nullptr);
				assert(external);
				const int screen = DefaultScreen(external);
				const unsigned long white = WhitePixel(external, screen);
				Window window = XCreateSimpleWindow(external, DefaultRootWindow(external),
					0, 0, 16, 16, 0, 0, white);
				assert(window);
				XMapWindow(external, window);
				XClearWindow(external, window);
				XSync(external, False);
				XImage *image = XGetImage(external, window, 0, 0, 16, 16, AllPlanes, ZPixmap);
				assert(image && XGetPixel(image, 1, 1) == white);
				XDestroyImage(image);
				XDestroyWindow(external, window);
				XCloseDisplay(external);
			});
			ePtr<gMainDC> current;
			assert(gMainDC::getInstance(current) == 0 && current.operator->() == visual.operator->());
			current = nullptr;
			{
				gPainter blocked(visual);
				blocked.resetClip(gRegion(eRect(0, 0, 16, 16)));
				blocked.setForegroundColor(gRGB(0, 0, 255));
				blocked.fill(eRect(0, 0, 16, 16));
				blocked.flush();
			}
			rc.invoke([&]() {
				assert(pixels[1 * 16 + 1] == 0xffff0000);
				assert(visual->startWindow(visualWindow, fallback));
			});
			stale.resetClip(gRegion(eRect(0, 0, 16, 16)));
			stale.setForegroundColor(gRGB(0, 255, 0));
			stale.fill(eRect(0, 0, 16, 16));
			stale.flush();
			rc.invoke([&]() { assert(pixels[1 * 16 + 1] == 0xffff0000); });
			{
				gPainter painter(visual);
				painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
				painter.setForegroundColor(gRGB(0, 0, 255));
				painter.fill(eRect(0, 0, 16, 16));
				painter.flush();
			}
			rc.invoke([&]() {
				assert(visual->isPresentingEGL());
				visualWindow.checkColor(false);
				assert(visual->stop());
				assert(!visual->unregisterAsMain());
				visualWindow.allowFallback = true;
				assert(visual->unregisterAsMain());
			});
			assert(fallbackCalls == 0);
		}
		ePtr<gMainDC> current;
		assert(gMainDC::getInstance(current) == -1);
		std::fprintf(stderr, "[EGL test] simulated visual suspension passed\n");
	}
	{
		ePtr<gEGLDC> visual = new gEGLDC(pixmap);
		X11TestWindow window;
		window.allowFallback = false;
		int fallbackCalls = 0, opens = 0, closes = 0;
		bool externalOpen = false, failOpen = false, failClose = false;
		auto fallback = [&](const gUnmanagedSurface &) {
			++fallbackCalls;
			return false;
		};
		auto open = [&]() {
			++opens;
			assert(!externalOpen && visual->islocked());
			if (failOpen)
				return false;
			externalOpen = true;
			return true;
		};
		auto close = [&]() {
			++closes;
			assert(externalOpen && visual->islocked());
			if (failClose)
				return false;
			externalOpen = false;
			return true;
		};
		rc.invoke([&]() {
			assert(visual->startWindow(window, fallback));
			TestVisualTeletext teletext(*visual, window, fallback, open, close);
			assert(!teletext.close());
			assert(teletext.open());
			assert(!teletext.open());
			assert(opens == 1 && closes == 0 && externalOpen);
			assert(teletext.close());
			assert(!teletext.close());
			assert(opens == 1 && closes == 1 && !externalOpen);
			assert(!visual->islocked() && fallbackCalls == 0);
		});
		{
			gPainter painter(visual);
			painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
			painter.setForegroundColor(gRGB(0, 0, 255));
			painter.fill(eRect(0, 0, 16, 16));
			painter.flush();
		}
		rc.invoke([&]() {
			assert(visual->isPresentingEGL());
			window.checkColor(false);
			window.failSuspend = true;
			TestVisualTeletext failedStop(*visual, window, fallback, open, close);
			assert(!failedStop.open());
			assert(!failedStop.open() && !failedStop.close());
			assert(opens == 1 && closes == 1 && !externalOpen);
			assert(visual->islocked());
			assert(visual->stop());
			assert(visual->startWindow(window, fallback));

			failOpen = true;
			TestVisualTeletext failedOpen(*visual, window, fallback, open, close);
			assert(!failedOpen.open());
			assert(!failedOpen.close() && visual->islocked());
			assert(opens == 2 && closes == 1 && !externalOpen);
			failOpen = false;
			assert(visual->startWindow(window, fallback));

			TestVisualTeletext failedClose(*visual, window, fallback, open, close);
			assert(failedClose.open());
			failClose = true;
			const int initBeforeClose = window.initCalls;
			assert(!failedClose.close());
			assert(!failedClose.close() && visual->islocked());
			assert(window.initCalls == initBeforeClose && externalOpen);
			failClose = false;
			assert(close());
			assert(visual->startWindow(window, fallback));

			TestVisualTeletext failedRestart(*visual, window, fallback, open, close);
			assert(failedRestart.open());
			window.failInit = true;
			assert(!failedRestart.close());
			assert(!failedRestart.close() && !externalOpen && visual->islocked());
			assert(fallbackCalls == 0);
			window.failInit = false;
			assert(visual->stop());
		});
		std::fprintf(stderr, "[EGL test] simulated teletext coordination passed\n");
	}
	if (testWrapper) {
		testVisualTeletextWrapper(rc, pixmap, pixels, false);
		testVisualTeletextWrapper(rc, pixmap, pixels, false, true);
	}
	testStartupSelection(rc, pixmap);
	testStartupChannel(rc, pixmap);
	ePtr<gEGLDC> dc = new gEGLDC(pixmap);
	std::vector<bool> readiness;
	const char *trialContinuePath = std::getenv("E2EGL_TEST_TRIAL_CONTINUE");
	const bool trialStopFailure = trialContinuePath && std::getenv("E2EGL_TEST_TRIAL_STOP_FAILURE");
	const char *trialLocalStop = trialContinuePath ? std::getenv("E2EGL_TEST_TRIAL_LOCAL_STOP") : nullptr;
	const char *trialHeartbeat = trialContinuePath ? std::getenv("E2EGL_TEST_TRIAL_HEARTBEAT") : nullptr;
	gEGLTrialChannel trialChannel;
	gEGLTrialStopSignal trialStopSignal;
	if (trialContinuePath)
		assert(trialChannel.adoptFromEnvironment());
	if (trialStopFailure || trialLocalStop)
		assert(trialStopSignal.init());
	int readinessSockets[2];
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, readinessSockets) == 0);
	auto expectReadinessByte = [&](unsigned char expected) {
		unsigned char received = 0xff;
		assert(recv(readinessSockets[0], &received, 1, MSG_DONTWAIT) == 1);
		assert(received == expected);
	};
	auto expectNoReadinessByte = [&]() {
		unsigned char received = 0xff;
		assert(recv(readinessSockets[0], &received, 1, MSG_DONTWAIT) == -1);
		assert(errno == EAGAIN || errno == EWOULDBLOCK);
	};
	assert(dc->setReadinessObserver([&](bool ready) {
		readiness.push_back(ready);
		assert(sendEGLTrialReadiness(readinessSockets[1], ready));
		if (trialContinuePath)
			assert(trialChannel.notify(ready));
	}));
	int presentationFailures = 0;
	assert(dc->setPresentationFailureObserver([&]() {
		++presentationFailures;
		assert(!dc->isPresentingEGL());
		if (trialStopFailure) {
			assert(close(trialStopSignal.fd()) == 0);
			trialStopSignal.requestOrExit();
			assert(false && "failed stop signal did not terminate the trial");
		}
		if (trialLocalStop)
			trialStopSignal.requestOrExit();
		if (trialContinuePath && std::getenv("E2EGL_TEST_TRIAL_PRESENT_FAILURE"))
			assert(trialChannel.notifyFatal());
	}));
	if (trialContinuePath && (std::getenv("E2EGL_TEST_TRIAL_PRESENT_FAILURE") || trialStopFailure || trialLocalStop))
		assert(dc->setSuspendOnPresentationFailure(true));
	X11TestWindow dcWindow;
	std::vector<uint32_t> fallbackPixels(16 * 16 * 2, 0);
	gUnmanagedSurface firstPage(16, 16, 32);
	firstPage.data = fallbackPixels.data();
	gUnmanagedSurface secondPage(firstPage);
	secondPage.data = fallbackPixels.data() + 16 * 16;
	bool failDcFallback = false;
	int dcFallbackCalls = 0;
	auto dcFallback = [&](const gUnmanagedSurface &source) {
		assert(eglGetCurrentContext() == EGL_NO_CONTEXT);
		assert(source.data == pixels.data() && source.stride == 16 * 4);
		++dcFallbackCalls;
		if (failDcFallback)
			return false;
		return copyFramebufferPages(source, firstPage, &secondPage, fallbackPixels.data(),
			fallbackPixels.size() * sizeof(uint32_t));
	};
	assert(dc->islocked());
	rc.invoke([&]() {
		assert(!dc->startWindow(dcWindow, {}));
		cpuSurface.stride = 1;
		assert(!dc->startWindow(dcWindow, dcFallback));
		cpuSurface.stride = 16 * 4;
		gEGLContext foreign;
		assert(foreign.initPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(!dc->startWindow(dcWindow, dcFallback));
		assert(dcWindow.initCalls == 0 && dcFallbackCalls == 0);
		assert(foreign.close());
		assert(dc->startWindow(dcWindow, dcFallback));
		assert(!dc->usingFallback() && !dc->lastPresentSucceeded() && !dc->isPresentingEGL());
		assert(dc->requestFixedResolution(16, 16, 32));
		assert(readiness.empty());
		expectNoReadinessByte();
		assert(!dc->setReadinessObserver({}));
		assert(!dc->setPresentationFailureObserver({}));
	});
	assert(!dc->stop());
	{
		eWidget root(nullptr);
		eWidgetDesktop desktop(eSize(16, 16));
		desktop.setDC(dc);
		desktop.setBackgroundColor(gRGB(0, 0, 0, 0xff));
		root.resize(eSize(4, 4));
		root.setBackgroundColor(gRGB(255, 0, 0));
		desktop.addRootWidget(&root);
		root.show();
		desktop.paint();
		{
			gPainter painter(dc);
			painter.sendShow(ePoint(0, 0), eSize(4, 4));
			painter.flush();
		}
		rc.invoke([&]() {
			assert(dc->lastPresentSucceeded() && !dc->usingFallback() && dc->isPresentingEGL());
			assert(dc->requestFixedResolution(16, 16, 32));
			assert(readiness.size() == 1 && readiness[0]);
			expectReadinessByte(0x01);
			expectNoReadinessByte();
			assert(pixels[1 * 16 + 1] == 0xffff0000 && pixels[5 * 16 + 5] == 0);
			dcWindow.checkColor(true);
		});
		root.setBackgroundColor(gRGB(0, 0, 255));
		root.invalidate();
		desktop.paint();
		rc.invoke([&]() {
			assert(dc->isPresentingEGL() && readiness.size() == 1);
			expectNoReadinessByte();
			assert(pixels[1 * 16 + 1] == 0xff0000ff && pixels[5 * 16 + 5] == 0);
			dcWindow.checkColor(false);
		});
		root.setBackgroundColor(gRGB(255, 0, 0));
		root.invalidate();
		desktop.paint();
		rc.invoke([&]() {
			assert(dc->isPresentingEGL() && readiness.size() == 1);
			expectNoReadinessByte();
			assert(pixels[1 * 16 + 1] == 0xffff0000 && pixels[5 * 16 + 5] == 0);
			dcWindow.checkColor(true);
		});
	}
	if (trialContinuePath) {
		using Ack = gEGLTrialChannel::Acknowledgment;
		const auto ackDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
		Ack acknowledgment;
		do {
			acknowledgment = trialChannel.checkAcknowledgment();
			assert(acknowledgment != Ack::failed && std::chrono::steady_clock::now() < ackDeadline);
			if (acknowledgment == Ack::pending)
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
		} while (acknowledgment == Ack::pending);
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
		while (access(trialContinuePath, F_OK) != 0) {
			assert(errno == ENOENT && std::chrono::steady_clock::now() < deadline);
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		if (std::getenv("E2EGL_TEST_NOTIFY_APPROVAL")) {
			using Approval = gEGLTrialChannel::Approval;
			Approval approval;
			do {
				approval = trialChannel.checkApproval();
				assert(approval != Approval::failed && std::chrono::steady_clock::now() < deadline);
				if (approval == Approval::pending)
					std::this_thread::sleep_for(std::chrono::milliseconds(10));
			} while (approval == Approval::pending);
			std::fprintf(stderr, "[EGL test] supervisor approval received\n");
		}
	}
	if (trialHeartbeat) {
		const bool stall = !std::strcmp(trialHeartbeat, "stall");
		const bool renderStall = !std::strcmp(trialHeartbeat, "render-stall");
		const bool queueStall = !std::strcmp(trialHeartbeat, "queue-stall");
		const bool queueRecover = !std::strcmp(trialHeartbeat, "queue-recover");
		const bool queueFull = queueStall || queueRecover;
		const bool renderAware = renderStall || queueFull || !std::strcmp(trialHeartbeat, "render-healthy");
		assert(stall || renderAware || !std::strcmp(trialHeartbeat, "healthy"));
		eMainloop heartbeatLoop;
		ePtr<eTimer> heartbeat = eTimer::create(&heartbeatLoop);
		gEGLTrialProgressProbe probe(rc);
		using ProbeOutcome = gEGLTrialProgressProbe::Outcome;
		int sent = 0;
		bool blockedObserved = false, blockedReported = false;
		bool queueSaturated = false, queueObserved = false, queueReported = false, queueReleased = false;
		int sentWhenBlocked = 0;
		int sentWhenFull = 0, queueBusyTicks = 0;
		std::atomic<bool> renderBlocked{false};
		std::chrono::steady_clock::time_point blockedSince, queueSince;
		heartbeat->timeout.connect([&]() {
			const auto outcome = renderAware ? probe.poll() : ProbeOutcome::progressed;
			if (outcome == ProbeOutcome::progressed) {
				assert(trialChannel.notifyHeartbeat());
				++sent;
			}
			if (renderStall && renderBlocked.load() && outcome == ProbeOutcome::pending) {
				if (!blockedObserved) {
					blockedObserved = true;
					blockedSince = std::chrono::steady_clock::now();
					sentWhenBlocked = sent;
				}
				assert(sent == sentWhenBlocked);
				if (!blockedReported && std::chrono::steady_clock::now() - blockedSince >= std::chrono::milliseconds(500)) {
					std::fprintf(stderr, "[EGL test] main loop active without render probe for 500ms\n");
					std::fflush(stderr);
					blockedReported = true;
				}
			}
			if (queueSaturated && !queueReleased && outcome == ProbeOutcome::queueBusy) {
				if (!queueObserved) {
					queueObserved = true;
					queueSince = std::chrono::steady_clock::now();
					sentWhenFull = sent;
				}
				++queueBusyTicks;
				assert(sent == sentWhenFull);
				if (!queueReported && std::chrono::steady_clock::now() - queueSince >= std::chrono::milliseconds(500)) {
					std::fprintf(stderr, "[EGL test] full render queue; main loop active for 500ms\n");
					std::fflush(stderr);
					queueReported = true;
				}
			}
		});
		heartbeat->start(100);
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(3500);
		while (std::chrono::steady_clock::now() < deadline)
			heartbeatLoop.iterate(10);
		assert(sent >= 10);
		std::fprintf(stderr, "[EGL test] main-loop heartbeats sent before %s\n", trialHeartbeat);
		std::fflush(stderr);
		if (stall) {
			std::this_thread::sleep_for(std::chrono::seconds(30));
			assert(false && "supervisor did not stop the stalled heartbeat trial");
		}
		if (renderStall) {
			const auto queueDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
			while (!rc.tryInvokeAsync([&]() {
				renderBlocked.store(true);
				std::this_thread::sleep_for(std::chrono::seconds(30));
			})) {
				assert(std::chrono::steady_clock::now() < queueDeadline);
				heartbeatLoop.iterate(10);
			}
			const auto stopDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
			while (std::chrono::steady_clock::now() < stopDeadline)
				heartbeatLoop.iterate(10);
			assert(false && "supervisor did not stop the stalled render thread trial");
		}
		if (queueFull) {
			std::promise<void> release;
			std::shared_future<void> gate = release.get_future().share();
			const auto queueDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
			while (!rc.tryInvokeAsync([&renderBlocked, gate]() {
				renderBlocked.store(true);
				gate.wait();
			})) {
				assert(std::chrono::steady_clock::now() < queueDeadline);
				heartbeatLoop.iterate(10);
			}
			const auto blockDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
			while (!renderBlocked.load()) {
				assert(std::chrono::steady_clock::now() < blockDeadline);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			int filled = 0;
			while (rc.tryInvokeAsync([]() {})) {
				++filled;
				assert(filled < MAXSIZE);
			}
			assert(filled == MAXSIZE - 1);
			queueSaturated = true;
			std::fprintf(stderr, "[EGL test] render queue filled to capacity\n");
			std::fflush(stderr);
			const auto fullDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
			while (!queueReported && std::chrono::steady_clock::now() < fullDeadline)
				heartbeatLoop.iterate(10);
			assert(queueReported && queueBusyTicks >= 3);
			if (queueStall) {
				const auto stopDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
				while (std::chrono::steady_clock::now() < stopDeadline)
					heartbeatLoop.iterate(10);
				assert(false && "supervisor did not stop the full render queue trial");
			}
			queueReleased = true;
			release.set_value();
			const int beforeRecovery = sent;
			const auto recoveryDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
			while (sent < beforeRecovery + 3 && std::chrono::steady_clock::now() < recoveryDeadline)
				heartbeatLoop.iterate(10);
			assert(sent >= beforeRecovery + 3);
			std::fprintf(stderr, "[EGL test] heartbeats resumed after queue recovery\n");
			std::fflush(stderr);
		}
		heartbeat->stop();
		rc.invoke([&]() {
			assert(dc->stop());
			assert(dc->setReadinessObserver({}));
			assert(dc->setPresentationFailureObserver({}));
		});
		assert(trialChannel.finish());
		assert(close(readinessSockets[0]) == 0 && close(readinessSockets[1]) == 0);
		pixmap = nullptr;
		XCloseDisplay(anchor);
		return;
	}
	if (trialContinuePath && std::getenv("E2EGL_TEST_TRIAL_RESOLUTION")) {
		rc.invoke([&]() {
			assert(!dc->requestFixedResolution(32, 16, 32));
			assert(dc->islocked() && !dc->isPresentingEGL());
			assert(readiness.size() == 2 && !readiness[1]);
			expectReadinessByte(0x00);
			if (std::getenv("E2EGL_TEST_TRIAL_FATAL"))
				assert(trialChannel.notifyFatal());
		});
		std::this_thread::sleep_for(std::chrono::seconds(5));
		assert(false && "supervisor did not stop the rejected trial");
	}
	if (trialContinuePath && std::getenv("E2EGL_TEST_TRIAL_CLOSE")) {
		trialChannel.close();
		std::this_thread::sleep_for(std::chrono::seconds(5));
		assert(false && "supervisor did not stop the disconnected trial");
	}
	if (trialLocalStop && !std::strcmp(trialLocalStop, "stalled-main")) {
		assert(std::getenv("E2EGL_TEST_TRIAL_PRESENT_FAILURE"));
		std::mutex mutex;
		std::condition_variable blocked;
		std::unique_lock<std::mutex> lock(mutex);
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		while (!rc.tryInvokeAsync([&]() {
			std::lock_guard<std::mutex> guard(mutex);
			glEnable(0);
		})) {
			assert(std::chrono::steady_clock::now() < deadline);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		{
			gPainter painter(dc);
			painter.flush();
		}
		std::fprintf(stderr, "[EGL test] main thread entering blocked wait\n");
		std::fflush(stderr);
		blocked.wait(lock, []() { return false; });
		assert(false && "blocked test unexpectedly resumed");
	}
	if (trialLocalStop) {
		const bool expectFailure = !std::strcmp(trialLocalStop, "failed");
		const bool expectTimeout = !std::strcmp(trialLocalStop, "timeout");
		assert(expectFailure || expectTimeout || !std::strcmp(trialLocalStop, "succeeded"));
		eMainloop stopLoop;
		gEGLTrialStopMonitor monitor;
		const auto stopStart = std::chrono::steady_clock::now();
		assert(monitor.start(expectTimeout ? 1500 : 10000));
		bool signaled = false, queued = false;
		std::atomic<bool> suspendEntered{false};
		ePtr<eSocketNotifier> notifier = eSocketNotifier::create(&stopLoop, trialStopSignal.fd(), eSocketNotifier::Read);
		notifier->activated.connect([&](int events) {
			assert(events & eSocketNotifier::Read);
			assert(trialStopSignal.consume());
			signaled = true;
		});
		ePtr<eTimer> timer = eTimer::create(&stopLoop);
		timer->timeout.connect([&]() {
			if (signaled && !queued) {
				queued = rc.tryInvokeAsync([&]() {
					assert(dc->islocked() && !dc->isPresentingEGL() && !dc->usingFallback());
					monitor.complete(dc->stop());
				});
			}
		});
		timer->start(5);
		rc.invoke([&]() {
			dcWindow.failSuspend = expectFailure;
			if (expectTimeout) {
				dcWindow.onSuspend = [&]() {
					suspendEntered.store(true);
					std::this_thread::sleep_for(std::chrono::seconds(30));
				};
			}
			glEnable(0);
		});
		{
			gPainter painter(dc);
			painter.flush();
		}
		using Outcome = gEGLTrialStopMonitor::Outcome;
		while (monitor.status() == Outcome::pending)
			stopLoop.iterate(10);
		assert(signaled && queued);
		assert(monitor.status() == (expectTimeout ? Outcome::timedOut : expectFailure ? Outcome::failed : Outcome::succeeded));
		if (expectTimeout) {
			assert(suspendEntered.load());
			assert(std::chrono::steady_clock::now() - stopStart >= std::chrono::milliseconds(1500));
		}
		std::fprintf(stderr, "[EGL test] supervised local stop %s\n", trialLocalStop);
		std::fflush(stderr);
		_exit(125);
	}
	if (trialContinuePath && (std::getenv("E2EGL_TEST_TRIAL_PRESENT_FAILURE") || trialStopFailure)) {
		rc.invoke([&]() { glEnable(0); });
		{
			gPainter painter(dc);
			painter.flush();
		}
		rc.invoke([&]() { assert(presentationFailures == 1); });
		std::this_thread::sleep_for(std::chrono::seconds(5));
		assert(false && "supervisor did not stop the failed EGL trial");
	}
	rc.invoke([&]() {
		assert(dc->stop() && !dc->isPresentingEGL());
		assert(readiness.size() == 2 && !readiness[1]);
		assert(presentationFailures == 0);
		expectReadinessByte(0x00);
	});
	if (trialContinuePath && std::getenv("E2EGL_TEST_TRIAL_REVOKE"))
		std::this_thread::sleep_for(std::chrono::seconds(5));
	rc.invoke([&]() {
		assert(dc->startWindow(dcWindow, dcFallback));
		assert(!dc->isPresentingEGL());
		gEGLGraphicsInfo graphics;
		assert(!dc->getGraphicsInfo(graphics));
	});
	{
		gPainter painter(dc);
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->isPresentingEGL());
		gEGLGraphicsInfo graphics;
		assert(dc->getGraphicsInfo(graphics));
		assert(!graphics.glesVersion.empty() && !graphics.renderer.empty());
		assert(readiness.size() == 3 && readiness[2]);
		expectReadinessByte(0x01);
		dcWindow.onSuspend = [&]() {
			assert(!dc->isPresentingEGL());
			assert(readiness.size() == 4 && !readiness[3]);
			assert(presentationFailures == 1);
			expectReadinessByte(0x00);
		};
		dcWindow.failSuspend = true;
		dcWindow.allowFallback = false;
		glEnable(0);
	});
	{
		gPainter painter(dc);
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->islocked() && !dc->lastPresentSucceeded() && !dc->usingFallback() && !dc->isPresentingEGL());
		assert(readiness.size() == 4 && !readiness[3]);
		dcWindow.onSuspend = [&]() { assert(!dc->isPresentingEGL()); };
		assert(dcFallbackCalls == 0 && pixels[1 * 16 + 1] == 0xff0000ff);
	});
	assert(!dc->retryFallback());
	int destroyed = 0;
	ePtr<gPixmap> queuedPixmap = new CountingPixmap(&cpuSurface, destroyed);
	gOpcode queued;
	queued.opcode = gOpcode::blit;
	queued.dc = dc.grabRef();
	queued.parm.blit = new gOpcode::para::pblit;
	queued.parm.blit->pixmap = queuedPixmap.grabRef();
	queuedPixmap = nullptr;
	rc.submit(queued);
	rc.invoke([&]() {
		assert(destroyed == 1 && pixels[1 * 16 + 1] == 0xff0000ff);
		assert(!dc->retryFallback() && dc->islocked());
		assert(dcFallbackCalls == 0 && !dc->isPresentingEGL());
		dcWindow.allowFallback = true;
		failDcFallback = true;
		assert(!dc->retryFallback() && dc->islocked());
		assert(dcFallbackCalls == 1);
		failDcFallback = false;
		assert(dc->retryFallback() && !dc->islocked());
		assert(dc->usingFallback() && dc->lastPresentSucceeded() && !dc->isPresentingEGL());
		gEGLGraphicsInfo graphics;
		assert(!dc->getGraphicsInfo(graphics));
		assert(readiness.size() == 4);
		expectNoReadinessByte();
		assert(dcFallbackCalls == 2 && fallbackPixels[1 * 16 + 1] == 0xff0000ff);
		assert(fallbackPixels[16 * 16 + 1 * 16 + 1] == 0xff0000ff);
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 4, 4)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 4, 4));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->lastPresentSucceeded() && dc->usingFallback());
		assert(dcFallbackCalls == 3 && fallbackPixels[1 * 16 + 1] == 0xffff0000);
		assert(fallbackPixels[16 * 16 + 1 * 16 + 1] == 0xffff0000);
		assert(dc->stop());
		assert(readiness.size() == 4 && dc->setReadinessObserver({}));
		assert(dc->setPresentationFailureObserver({}));
		assert(close(readinessSockets[0]) == 0);
		assert(!sendEGLTrialReadiness(readinessSockets[1], true));
		assert(close(readinessSockets[1]) == 0);
		int fullSockets[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, fullSockets) == 0);
		const int sendBufferSize = 4096;
		assert(setsockopt(fullSockets[1], SOL_SOCKET, SO_SNDBUF, &sendBufferSize, sizeof(sendBufferSize)) == 0);
		char buffer[4096] = {};
		while (send(fullSockets[1], buffer, sizeof(buffer), MSG_DONTWAIT | MSG_NOSIGNAL) > 0) {}
		assert(errno == EAGAIN || errno == EWOULDBLOCK);
		assert(!sendEGLTrialReadiness(fullSockets[1], true));
		assert(close(fullSockets[0]) == 0 && close(fullSockets[1]) == 0);
		int trialSockets[2], trialAck[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, trialSockets) == 0 && pipe(trialAck) == 0);
		gEGLTrialChannel channel;
		assert(!channel.adopt(trialSockets[1], trialAck[1]));
		assert(!channel.adopt(trialSockets[1], trialSockets[0]));
		assert(channel.adopt(trialSockets[1], trialAck[0]));
		assert(!channel.adopt(trialSockets[1], trialAck[0]));
		assert((fcntl(trialSockets[1], F_GETFD) & FD_CLOEXEC) != 0);
		assert((fcntl(trialAck[0], F_GETFD) & FD_CLOEXEC) != 0);
		assert(channel.notify(true));
		using Ack = gEGLTrialChannel::Acknowledgment;
		assert(channel.checkAcknowledgment() == Ack::pending);
		assert(!channel.notifyHeartbeat());
		assert(write(trialAck[1], "\x06", 1) == 1);
		assert(channel.checkAcknowledgment() == Ack::acknowledged);
		assert(channel.checkAcknowledgment() == Ack::acknowledged);
		unsigned char event = 0;
		assert(recv(trialSockets[0], &event, 1, 0) == 1 && event == 0x01);
		assert(channel.notifyHeartbeat());
		assert(recv(trialSockets[0], &event, 1, 0) == 1 && event == 0x04);
		assert(channel.notifyFatal());
		assert(recv(trialSockets[0], &event, 1, 0) == 1 && event == 0x02);
		assert(close(trialSockets[0]) == 0);
		assert(!channel.notify(false));
		assert(fcntl(trialSockets[1], F_GETFD) == -1 && errno == EBADF);
		assert(fcntl(trialAck[0], F_GETFD) == -1 && errno == EBADF);
		assert(channel.acknowledgmentFd() == -1 && !channel.notify(true));
		assert(close(trialAck[1]) == 0);
		for (int scenario = 0; scenario < 5; ++scenario) {
			int sockets[2], ack[2];
			assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0 && pipe(ack) == 0);
			gEGLTrialChannel checked;
			assert(checked.adopt(sockets[1], ack[0]));
			if (scenario == 0)
				assert(write(ack[1], "\x07", 1) == 1);
			if (scenario >= 2)
				assert(write(ack[1], "\x06", 1) == 1);
			if (scenario >= 3) {
				assert(checked.checkAcknowledgment() == Ack::acknowledged);
				if (scenario == 3)
					assert(write(ack[1], "\x06", 1) == 1);
			}
			if (scenario == 1 || scenario == 2 || scenario == 4)
				assert(close(ack[1]) == 0);
			assert(checked.checkAcknowledgment() == Ack::failed);
			assert(checked.acknowledgmentFd() == -1);
			assert(recv(sockets[0], &event, 1, 0) == 0);
			assert(close(sockets[0]) == 0);
			if (scenario == 0 || scenario == 3)
				assert(close(ack[1]) == 0);
		}
		int closeSockets[2], closeAck[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, closeSockets) == 0 && pipe(closeAck) == 0);
		{
			gEGLTrialChannel owned;
			assert(owned.adopt(closeSockets[1], closeAck[0]));
		}
		assert(recv(closeSockets[0], &event, 1, 0) == 0);
		assert(fcntl(closeAck[0], F_GETFD) == -1 && errno == EBADF);
		assert(close(closeSockets[0]) == 0 && close(closeAck[1]) == 0);
		int doneSockets[2], doneAck[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, doneSockets) == 0 && pipe(doneAck) == 0);
		{
			gEGLTrialChannel done;
			assert(done.adopt(doneSockets[1], doneAck[0]));
			assert(done.finish());
		}
		assert(recv(doneSockets[0], &event, 1, 0) == 1 && event == 0x03);
		assert(recv(doneSockets[0], &event, 1, 0) == 0);
		assert(close(doneSockets[0]) == 0 && close(doneAck[1]) == 0);
		int blockedSockets[2], blockedAck[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, blockedSockets) == 0 && pipe(blockedAck) == 0);
		assert(setsockopt(blockedSockets[1], SOL_SOCKET, SO_SNDBUF, &sendBufferSize, sizeof(sendBufferSize)) == 0);
		gEGLTrialChannel blocked;
		assert(blocked.adopt(blockedSockets[1], blockedAck[0]));
		while (send(blockedSockets[1], buffer, sizeof(buffer), MSG_DONTWAIT | MSG_NOSIGNAL) > 0) {}
		assert(errno == EAGAIN || errno == EWOULDBLOCK);
		assert(!blocked.notify(true));
		assert(fcntl(blockedSockets[1], F_GETFD) == -1 && errno == EBADF);
		assert(fcntl(blockedAck[0], F_GETFD) == -1 && errno == EBADF);
		ssize_t received;
		do {
			received = recv(blockedSockets[0], buffer, sizeof(buffer), 0);
		} while (received > 0);
		assert(received == 0);
		assert(close(blockedSockets[0]) == 0 && close(blockedAck[1]) == 0);
		assert(dc->islocked() && !dc->lastPresentSucceeded() && !dc->usingFallback() && !dc->isPresentingEGL());
		assert(dc->startWindow(dcWindow, dcFallback));
		cpuSurface.stride = 4;
	});
	{
		gPainter painter(dc);
		painter.fill(eRect(0, 0, 4, 4));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->islocked() && !dc->lastPresentSucceeded());
		assert(pixels[1 * 16 + 1] == 0xffff0000);
		cpuSurface.stride = 16 * 4;
		assert(dc->stop());
		dcWindow.failInit = true;
		dcWindow.suspendFailures = 2;
		assert(!dc->startWindow(dcWindow, dcFallback));
		assert(dc->islocked() && !dc->lastPresentSucceeded());
		assert(dcFallbackCalls == 3);
		assert(dc->retryFallback());
		assert(dc->usingFallback() && dc->lastPresentSucceeded() && !dc->isPresentingEGL());
		assert(dcFallbackCalls == 4 && fallbackPixels[1 * 16 + 1] == 0xffff0000);
		assert(dc->stop());
		assert(dc->islocked() && !dc->lastPresentSucceeded() && !dc->usingFallback() && !dc->isPresentingEGL());
	});

	rc.invoke([&]() {
		dcWindow.failInit = false;
		assert(dc->startWindow(dcWindow, dcFallback));
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	bool handedOver = false;
	assert(!dc->stopForFramebuffer());
	rc.invoke([&]() {
		assert(dc->isPresentingEGL());
		dcWindow.checkColor(true);
		dcWindow.failSuspend = true;
		handedOver = dc->stopForFramebuffer();
		assert(!handedOver && dc->islocked() && !dc->isPresentingEGL());
	});
	{
		gPainter painter(dc);
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(pixels[1 * 16 + 1] == 0xffff0000);
		handedOver = dc->stopForFramebuffer();
		assert(handedOver);
		assert(!dc->startWindow(dcWindow, dcFallback));
	});
	assert(!dc->finishFramebufferHandover());
	rc.invoke([&]() {
		assert(dc->finishFramebufferHandover());
		assert(!dc->finishFramebufferHandover());
		assert(dc->startWindow(dcWindow, dcFallback));
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->isPresentingEGL());
		dcWindow.checkColor(false);
		dcWindow.allowFallback = false;
		assert(!dc->stopForFramebuffer());
		assert(dc->islocked() && !dc->isPresentingEGL());
		assert(!dc->stopForFramebuffer());
		dcWindow.allowFallback = true;
		assert(dc->startWindow(dcWindow, dcFallback));
		assert(dc->stopForFramebuffer());
		assert(!dc->startWindow(dcWindow, dcFallback));
	});

	bool framebufferBusy = true;
	bool framebufferOwned = false;
	auto lockFramebuffer = [&]() {
		if (framebufferBusy)
			return false;
		framebufferBusy = framebufferOwned = true;
		return true;
	};
	auto unlockFramebuffer = [&]() {
		assert(framebufferOwned);
		framebufferOwned = framebufferBusy = false;
	};
	assert(!lockFramebuffer());
	rc.invoke([&]() {
		assert(dc->stop());
		assert(!dc->startWindow(dcWindow, dcFallback));
	});
	assert(framebufferBusy && !framebufferOwned);
	framebufferBusy = false;
	rc.invoke([&]() {
		assert(dc->finishFramebufferHandover());
		assert(dc->startWindow(dcWindow, dcFallback));
		assert(dc->stopForFramebuffer());
	});
	assert(lockFramebuffer());
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(pixels[1 * 16 + 1] == 0xff0000ff);
		assert(dc->stop());
		assert(!dc->startWindow(dcWindow, dcFallback));
	});
	assert(framebufferOwned);
	unlockFramebuffer();
	rc.invoke([&]() {
		assert(dc->finishFramebufferHandover());
		assert(dc->startWindow(dcWindow, dcFallback));
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->isPresentingEGL() && pixels[1 * 16 + 1] == 0xffff0000);
		dcWindow.checkColor(true);
		assert(dc->stop());
	});

	using Handover = gEGLFramebufferHandover;
	using Result = Handover::AcquireResult;
	std::unique_ptr<Handover> framebufferHandover;
	int acquireCalls = 0, releaseCalls = 0, restartCalls = 0;
	bool busy = false, owned = false, failRelease = false, failRestart = false;
	std::mutex framebufferMutex;
	auto externalTryLock = [&]() {
		std::lock_guard<std::mutex> guard(framebufferMutex);
		if (busy)
			return false;
		busy = true;
		return true;
	};
	auto externalUnlock = [&]() {
		std::lock_guard<std::mutex> guard(framebufferMutex);
		assert(busy && !owned);
		busy = false;
	};
	rc.invoke([&]() {
		assert(dc->startWindow(dcWindow, dcFallback));
		framebufferHandover.reset(new Handover(*dc,
			[&]() {
				std::lock_guard<std::mutex> guard(framebufferMutex);
				++acquireCalls;
				if (busy)
					return Result::busy;
				busy = owned = true;
				return Result::acquired;
			},
			[&]() {
				std::lock_guard<std::mutex> guard(framebufferMutex);
				++releaseCalls;
				assert(owned);
				if (failRelease)
					return false;
				busy = owned = false;
				return true;
			},
			[&]() {
				std::lock_guard<std::mutex> guard(framebufferMutex);
				++restartCalls;
				assert(!busy && !owned);
				return !failRestart && dc->startWindow(dcWindow, dcFallback);
			}));
	});
	assert(framebufferHandover->acquire() == Result::error);
	assert(!framebufferHandover->releaseAndRestart());
	std::promise<void> externalAcquired, externalRelease;
	auto externalReady = externalAcquired.get_future();
	auto externalMayRelease = externalRelease.get_future();
	std::thread externalUser([&]() {
		assert(externalTryLock());
		externalAcquired.set_value();
		externalMayRelease.wait();
		externalUnlock();
	});
	externalReady.wait();
	rc.invoke([&]() {
		assert(framebufferHandover->acquire() == Result::busy);
		assert(framebufferHandover->acquire() == Result::busy);
		assert(!framebufferHandover->releaseAndRestart());
		assert(acquireCalls == 2 && releaseCalls == 0 && restartCalls == 0);
		assert(!dc->startWindow(dcWindow, dcFallback));
	});
	externalRelease.set_value();
	externalUser.join();
	rc.invoke([&]() {
		assert(framebufferHandover->acquire() == Result::acquired);
		assert(framebufferHandover->acquire() == Result::error);
		assert(!dc->startWindow(dcWindow, dcFallback));
	});
	bool contenderAcquired = false;
	std::thread contender([&]() { contenderAcquired = externalTryLock(); });
	contender.join();
	assert(!contenderAcquired);
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(pixels[1 * 16 + 1] == 0xffff0000);
		assert(framebufferHandover->releaseAndRestart());
		assert(!framebufferHandover->releaseAndRestart());
		assert(acquireCalls == 3 && releaseCalls == 1 && restartCalls == 1);
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->isPresentingEGL());
		dcWindow.checkColor(false);
		failRelease = true;
		assert(framebufferHandover->acquire() == Result::acquired);
		assert(!framebufferHandover->releaseAndRestart());
		assert(!framebufferHandover->releaseAndRestart());
		assert(framebufferHandover->acquire() == Result::error);
		assert(owned && releaseCalls == 2 && restartCalls == 1);
		assert(!dc->startWindow(dcWindow, dcFallback));
		owned = busy = false; // Test-only recovery of the simulated framebuffer.
		assert(dc->finishFramebufferHandover());
		assert(dc->startWindow(dcWindow, dcFallback));
		assert(dc->stop());

		failRelease = false;
		failRestart = true;
		assert(dc->startWindow(dcWindow, dcFallback));
		framebufferHandover.reset(new Handover(*dc,
			[&]() { busy = owned = true; return Result::acquired; },
			[&]() { busy = owned = false; return true; },
			[&]() { ++restartCalls; return false; }));
		assert(framebufferHandover->acquire() == Result::acquired);
		assert(!framebufferHandover->releaseAndRestart());
		assert(!framebufferHandover->releaseAndRestart());
		assert(framebufferHandover->acquire() == Result::error);
		assert(!owned && !busy && dc->islocked() && restartCalls == 2);
		assert(dc->startWindow(dcWindow, dcFallback));
		assert(dc->stop());

		assert(dc->startWindow(dcWindow, dcFallback));
		framebufferHandover.reset(new Handover(*dc,
			[&]() { ++acquireCalls; return Result::error; },
			[&]() { ++releaseCalls; return true; }, []() { return true; }));
		assert(framebufferHandover->acquire() == Result::error);
		assert(framebufferHandover->acquire() == Result::error);
		assert(!framebufferHandover->releaseAndRestart());
		assert(acquireCalls == 5 && releaseCalls == 2);
		assert(!dc->startWindow(dcWindow, dcFallback));
		assert(dc->finishFramebufferHandover()); // Simulated external recovery.
		assert(dc->startWindow(dcWindow, dcFallback));
		assert(dc->stop());

		dcWindow.allowFallback = false;
		assert(dc->startWindow(dcWindow, dcFallback));
		framebufferHandover.reset(new Handover(*dc,
			[&]() { ++acquireCalls; return Result::acquired; },
			[]() { return true; }, []() { return true; }));
		assert(framebufferHandover->acquire() == Result::error);
		assert(acquireCalls == 5 && dc->islocked());
		dcWindow.allowFallback = true;
		framebufferHandover.reset();
	});

	for (bool closeBeforeReturn : {true, false}) {
		int simulatedDisplay[2];
		assert(pipe(simulatedDisplay) == 0);
		bool uiFinished = false, descriptorClosed = false, framebufferOwned = false;
		int restartAttempts = 0;
		std::unique_ptr<Handover> teletextHandover;
		rc.invoke([&]() {
			assert(dc->startWindow(dcWindow, dcFallback));
			teletextHandover.reset(new Handover(*dc,
				[&]() {
					assert(!framebufferOwned);
					framebufferOwned = true;
					return Result::acquired;
				},
				[&]() {
					assert(framebufferOwned && uiFinished);
					if (!descriptorClosed)
						return false;
					framebufferOwned = false;
					return true;
				},
				[&]() {
					++restartAttempts;
					assert(!framebufferOwned);
					return dc->startWindow(dcWindow, dcFallback);
				}));
			assert(teletextHandover->acquire() == Result::acquired);
		});
		std::thread simulatedUi([&]() {
			if (closeBeforeReturn) {
				assert(close(simulatedDisplay[1]) == 0);
				descriptorClosed = true;
			}
			uiFinished = true;
		});
		simulatedUi.join();
		assert(uiFinished);
		if (!descriptorClosed)
			assert(fcntl(simulatedDisplay[1], F_GETFD) >= 0);
		rc.invoke([&]() {
			assert(teletextHandover->releaseAndRestart() == closeBeforeReturn);
			if (closeBeforeReturn) {
				assert(!framebufferOwned && restartAttempts == 1);
				assert(dc->stop());
			} else {
				assert(framebufferOwned && restartAttempts == 0);
				assert(!teletextHandover->releaseAndRestart());
				assert(!dc->startWindow(dcWindow, dcFallback));
			}
		});
		if (!descriptorClosed) {
			assert(close(simulatedDisplay[1]) == 0);
			framebufferOwned = false;
			rc.invoke([&]() {
				assert(dc->finishFramebufferHandover()); // Simulated external recovery.
				assert(dc->startWindow(dcWindow, dcFallback));
				assert(dc->stop());
			});
		}
		rc.invoke([&]() { teletextHandover.reset(); });
		assert(close(simulatedDisplay[0]) == 0);
	}
	std::fprintf(stderr, "[EGL test] simulated teletext handover passed\n");

	rc.invoke([&]() { assert(dc->startWindow(dcWindow, dcFallback)); });
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(255, 0, 0));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() { assert(pixels[1 * 16 + 1] == 0xffff0000); });
	int untrackedDestroyed = 0;
	ePtr<gPixmap> untracked = new CountingPixmap(&cpuSurface, untrackedDestroyed);
	gOpcode untrackedOp;
	untrackedOp.opcode = gOpcode::blit;
	untrackedOp.dc = dc.grabRef();
	untrackedOp.parm.blit = new gOpcode::para::pblit;
	untrackedOp.parm.blit->pixmap = untracked.grabRef();
	untracked = nullptr;
	rc.submit(untrackedOp);
	rc.invoke([&]() {
		assert(untrackedDestroyed == 1 && pixels[1 * 16 + 1] == 0xffff0000);
	});

	int staleDestroyed = 0;
	std::promise<void> painterReady, resumePainter;
	auto ready = painterReady.get_future();
	auto resume = resumePainter.get_future();
	std::thread delayedPainter([&]() {
		gPainter stale(dc);
		painterReady.set_value();
		resume.wait();
		stale.resetClip(gRegion(eRect(0, 0, 16, 16)));
		stale.setForegroundColor(gRGB(0, 0, 255));
		stale.fill(eRect(0, 0, 16, 16));
		ePtr<gPixmap> pixmap = new CountingPixmap(&cpuSurface, staleDestroyed);
		stale.blit(pixmap, ePoint(0, 0));
		pixmap = nullptr;
		stale.flush();
	});
	ready.wait();
	rc.invoke([&]() { assert(dc->stopForFramebuffer()); });
	{
		gPainter suspended(dc);
		rc.invoke([&]() {
			assert(dc->finishFramebufferHandover());
			assert(dc->startWindow(dcWindow, dcFallback));
		});
		suspended.resetClip(gRegion(eRect(0, 0, 16, 16)));
		suspended.setForegroundColor(gRGB(0, 0, 255));
		suspended.fill(eRect(0, 0, 16, 16));
		suspended.flush();
	}
	rc.invoke([&]() {
		assert(pixels[1 * 16 + 1] == 0xffff0000 && !dc->isPresentingEGL());
	});
	resumePainter.set_value();
	delayedPainter.join();
	rc.invoke([&]() {
		assert(staleDestroyed == 1);
		assert(pixels[1 * 16 + 1] == 0xffff0000 && !dc->isPresentingEGL());
	});
	{
		gPainter painter(dc);
		painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
		painter.setForegroundColor(gRGB(0, 0, 255));
		painter.fill(eRect(0, 0, 16, 16));
		painter.flush();
	}
	rc.invoke([&]() {
		assert(dc->isPresentingEGL() && pixels[1 * 16 + 1] == 0xff0000ff);
		dcWindow.checkColor(false);
	});
	{
		std::vector<uint32_t> spinnerPixels(4 * 4, 0xffff0000);
		gUnmanagedSurface spinnerSurface(4, 4, 32);
		spinnerSurface.data = spinnerPixels.data();
		ePtr<gPixmap> spinnerFrame = new gPixmap(&spinnerSurface);
		dc->setSpinner(eRect(0, 0, 4, 4), &spinnerFrame, 1);
		auto spinnerEvent = [&](gOpcode::Opcode operation) {
			gOpcode opcode = {};
			opcode.opcode = operation;
			dc->exec(&opcode);
			opcode.opcode = gOpcode::flush;
			dc->exec(&opcode);
			assert(dc->isPresentingEGL());
		};
		rc.invoke([&]() {
			spinnerEvent(gOpcode::enableSpinner);
			assert(pixels[1 * 16 + 1] != 0xff0000ff);
			assert(dc->stop());
			assert(dc->startWindow(dcWindow, dcFallback));
		});
		{
			gPainter painter(dc);
			painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
			painter.setForegroundColor(gRGB(0, 255, 0));
			painter.fill(eRect(0, 0, 16, 16));
			painter.flush();
		}
		rc.invoke([&]() {
			assert(pixels[1 * 16 + 1] == 0xff00ff00);
			spinnerEvent(gOpcode::disableSpinner);
			assert(pixels[1 * 16 + 1] == 0xff00ff00);
			spinnerEvent(gOpcode::enableSpinner);
			assert(pixels[1 * 16 + 1] != 0xff00ff00);
			assert(dc->stop());
			assert(dc->startWindow(dcWindow, dcFallback));
		});
		{
			gPainter painter(dc);
			painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
			painter.setForegroundColor(gRGB(0, 0, 255));
			painter.fill(eRect(0, 0, 16, 16));
			painter.flush();
		}
		rc.invoke([&]() {
			assert(pixels[1 * 16 + 1] == 0xff0000ff);
			spinnerEvent(gOpcode::incrementSpinner);
			assert(pixels[1 * 16 + 1] != 0xff0000ff);
			spinnerEvent(gOpcode::disableSpinner);
			assert(pixels[1 * 16 + 1] == 0xff0000ff);
			assert(dc->stop());
		});
		dc = nullptr;
	}

	{
		ePtr<gEGLDC> stopped = new gEGLDC(pixmap);
		X11TestWindow stoppedWindow;
		std::vector<bool> stoppedReadiness;
		int failures = 0;
		eMainloop stopLoop;
		gEGLTrialStopSignal stopSignal;
		assert(!stopSignal.request() && !stopSignal.consume());
		assert(stopSignal.init() && !stopSignal.init());
		assert((fcntl(stopSignal.fd(), F_GETFD) & FD_CLOEXEC) != 0);
		assert((fcntl(stopSignal.fd(), F_GETFL) & O_NONBLOCK) != 0);
		assert(eventfd_write(stopSignal.fd(), std::numeric_limits<eventfd_t>::max() - 1) == 0);
		assert(stopSignal.request() && stopSignal.consume());
		assert(eventfd_write(stopSignal.fd(), std::numeric_limits<eventfd_t>::max() - 1) == 0);
		stopSignal.requestOrExit();
		assert(stopSignal.consume());
		bool stopRequested = false;
		int stopNotifications = 0;
		gEGLTrialStopMonitor stopMonitor;
		assert(stopMonitor.start(10000));
		const std::thread::id mainThread = std::this_thread::get_id();
		ePtr<eSocketNotifier> stopNotifier = eSocketNotifier::create(&stopLoop, stopSignal.fd(), eSocketNotifier::Read);
		stopNotifier->activated.connect([&](int events) {
			assert((events & eSocketNotifier::Read) && std::this_thread::get_id() == mainThread);
			assert(stopSignal.consume());
			++stopNotifications;
			if (rc.tryInvokeAsync([&]() { assert(stopMonitor.complete(stopped->stop())); }))
				stopRequested = true;
			else
				assert(stopSignal.request());
		});
		int failedSockets[2], failedAck[2];
		assert(socketpair(AF_UNIX, SOCK_STREAM, 0, failedSockets) == 0 && pipe(failedAck) == 0);
		gEGLTrialChannel failedChannel;
		assert(failedChannel.adopt(failedSockets[1], failedAck[0]));
		assert(close(failedSockets[0]) == 0);
		assert(stopped->setSuspendOnPresentationFailure(true));
		assert(stopped->setReadinessObserver([&](bool ready) { stoppedReadiness.push_back(ready); }));
		assert(stopped->setPresentationFailureObserver([&]() {
			++failures;
			assert(stoppedReadiness.size() == 2 && !stoppedReadiness[1]);
			assert(stoppedWindow.suspendCalls == 0);
			assert(!failedChannel.notifyFatal());
			assert(stopSignal.request());
			assert(stopSignal.request());
		}));
		const int initialFallbackCalls = dcFallbackCalls;
		rc.invoke([&]() {
			assert(stopped->startWindow(stoppedWindow, dcFallback));
			assert(!stopped->setSuspendOnPresentationFailure(false));
		});
		{
			gPainter painter(stopped);
			painter.flush();
		}
		rc.invoke([&]() {
			assert(stopped->isPresentingEGL() && stoppedReadiness.size() == 1 && stoppedReadiness[0]);
			glEnable(0);
		});
		gPainter stale(stopped);
		{
			gPainter painter(stopped);
			painter.flush();
		}
		rc.invoke([&]() {
			assert(failures == 1 && stopped->islocked() && !stopped->isPresentingEGL());
			assert(stoppedWindow.suspendCalls == 0 && dcFallbackCalls == initialFallbackCalls);
			assert(!stopped->retryFallback());
			assert(stoppedWindow.suspendCalls == 0 && dcFallbackCalls == initialFallbackCalls);
		});
		const uint32_t previousPixel = pixels[1 * 16 + 1];
		stale.setForegroundColor(gRGB(255, 0, 0));
		stale.fill(eRect(0, 0, 16, 16));
		stale.flush();
		rc.invoke([&]() {
			assert(pixels[1 * 16 + 1] == previousPixel);
			stoppedWindow.failSuspend = true;
		});
		assert(!stopRequested);
		stopLoop.iterate(50);
		assert(stopRequested && stopNotifications >= 1 && !stopSignal.consume());
		assert(close(failedAck[1]) == 0);
		rc.invoke([&]() {
			assert(!stopped->retryFallback() && stoppedWindow.suspendCalls == 1);
			assert(stopped->stop());
			assert(stoppedWindow.suspendCalls == 2 && dcFallbackCalls == initialFallbackCalls);
			assert(!stopped->startWindow(stoppedWindow, dcFallback));
			assert(!stopped->setSuspendOnPresentationFailure(false));
		});
		assert(stopMonitor.status() == gEGLTrialStopMonitor::Outcome::failed);
	}

	const int rejectedModes[][3] = {{32, 16, 32}, {16, 32, 32}, {16, 16, 16}, {0, 16, 32}};
	for (const auto &mode : rejectedModes) {
		ePtr<gEGLDC> fixed = new gEGLDC(pixmap);
		X11TestWindow fixedWindow;
		std::vector<bool> fixedReadiness;
		int resolutionFailures = 0;
		assert(fixed->setReadinessObserver([&](bool ready) { fixedReadiness.push_back(ready); }));
		assert(fixed->setResolutionFailureObserver([&]() {
			++resolutionFailures;
			assert(fixed->islocked() && !fixed->isPresentingEGL());
			assert(fixedReadiness.size() == 2 && !fixedReadiness[1]);
		}));
		rc.invoke([&]() { assert(fixed->startWindow(fixedWindow, dcFallback)); });
		{
			gPainter painter(fixed);
			painter.resetClip(gRegion(eRect(0, 0, 16, 16)));
			painter.setForegroundColor(gRGB(255, 0, 0));
			painter.fill(eRect(0, 0, 16, 16));
			painter.flush();
		}
		gPainter stale(fixed);
		assert(!fixed->requestFixedResolution(mode[0], mode[1], mode[2]));
		rc.invoke([&]() {
			assert(fixed->isPresentingEGL() && fixedReadiness.size() == 1 && fixedReadiness[0]);
			assert(fixed->requestFixedResolution(16, 16, 32));
			assert(!fixed->requestFixedResolution(mode[0], mode[1], mode[2]));
			assert(fixed->islocked() && !fixed->isPresentingEGL());
			assert(fixedReadiness.size() == 2 && !fixedReadiness[1]);
			assert(resolutionFailures == 1 && !fixed->setResolutionFailureObserver({}));
			assert(!fixed->requestFixedResolution(16, 16, 32));
			assert(resolutionFailures == 1);
			assert(!fixed->retryFallback());
		});
		stale.setForegroundColor(gRGB(0, 0, 255));
		stale.fill(eRect(0, 0, 16, 16));
		stale.flush();
		rc.invoke([&]() {
			assert(pixels[1 * 16 + 1] == 0xffff0000);
			fixedWindow.onSuspend = [&]() { assert(fixedReadiness.size() == 2 && !fixedReadiness[1]); };
			assert(fixed->stop());
			assert(!fixed->startWindow(fixedWindow, dcFallback));
		});
	}
	pixmap = nullptr;
	if (trialContinuePath)
		assert(trialChannel.finish());
	XCloseDisplay(anchor);
}
