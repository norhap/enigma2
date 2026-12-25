#define eTuxtxtApp IsolatedTuxtxtApp
#include "test_tuxtxt_shims.h"
#undef eTuxtxtApp
#undef fbClass
#undef eDBoxLCD

#include <cassert>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#ifdef NDEBUG
#error "Teletext wrapper tests require assertions"
#endif

class TestFramebuffer;
TestFramebuffer *testLockRetainedFramebuffer();
void testUnlockRetainedFramebuffer(TestFramebuffer *framebuffer);

namespace
{
enum class Event { framebufferLock, lcdLock, uiStart, uiEnd, lcdUnlock, lcdUpdate, framebufferUnlock, closed };
std::mutex mutex;
std::condition_variable changed;
std::vector<Event> events;
bool failLock = false;
bool failRestoration = false;
bool workerStarted = false;
bool finishWorker = false;
std::thread::id workerThread;
std::function<void()> suspendEgl;
std::function<void()> resumeEgl;
bool useRetainedFramebuffer = false;
TestFramebuffer *lockedFramebuffer = nullptr;
thread_local bool failThreadCreation = false;

void record(Event event)
{
	std::lock_guard<std::mutex> guard(mutex);
	events.push_back(event);
}
}

extern "C" int __real_pthread_create(pthread_t *, const pthread_attr_t *,
	void *(*)(void *), void *);

extern "C" int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
	void *(*start)(void *), void *argument)
{
	if (failThreadCreation) {
		failThreadCreation = false;
		return EAGAIN;
	}
	return __real_pthread_create(thread, attr, start, argument);
}

TestTuxtxtFramebuffer *TestTuxtxtFramebuffer::getInstance()
{
	static TestTuxtxtFramebuffer framebuffer;
	return &framebuffer;
}

int TestTuxtxtFramebuffer::lock()
{
	record(Event::framebufferLock);
	if (failLock)
		return -1;
	suspendEgl();
	if (useRetainedFramebuffer) {
		assert(!lockedFramebuffer);
		lockedFramebuffer = testLockRetainedFramebuffer();
	}
	return 1;
}

void TestTuxtxtFramebuffer::unlock()
{
	record(Event::framebufferUnlock);
	if (useRetainedFramebuffer) {
		assert(lockedFramebuffer);
		testUnlockRetainedFramebuffer(lockedFramebuffer);
		lockedFramebuffer = nullptr;
	}
	resumeEgl();
}

bool TestTuxtxtFramebuffer::unlockForEGL()
{
	unlock();
	return !failRestoration;
}

TestTuxtxtLCD *TestTuxtxtLCD::getInstance()
{
	static TestTuxtxtLCD lcd;
	return &lcd;
}

int TestTuxtxtLCD::lock()
{
	record(Event::lcdLock);
	return 0;
}

void TestTuxtxtLCD::unlock()
{
	record(Event::lcdUnlock);
}

void TestTuxtxtLCD::update()
{
	record(Event::lcdUpdate);
}

extern "C" int test_tuxtxt_run_ui(int pid, int demux)
{
	std::unique_lock<std::mutex> lock(mutex);
	assert(pid == 0 && demux == 0);
	workerThread = std::this_thread::get_id();
	events.push_back(Event::uiStart);
	workerStarted = true;
	changed.notify_one();
	changed.wait(lock, [] { return finishWorker; });
	events.push_back(Event::uiEnd);
	return 0;
}

extern "C" int test_tuxtxt_init() { return 0; }
extern "C" void test_tuxtxt_start(int, int) {}
extern "C" int test_tuxtxt_stop() { return 0; }
extern "C" void test_tuxtxt_close() {}
extern "C" void test_tuxtxt_handlePressedKey(int) {}

void testTuxtxtWrapper(eApplication &app, const std::function<void()> &suspend,
	const std::function<void()> &resume, const std::function<void()> &whileOpen,
	bool shareRetainedFramebuffer)
{
	assert(suspend && resume && whileOpen);
	assert(!lockedFramebuffer && !useRetainedFramebuffer);
	useRetainedFramebuffer = shareRetainedFramebuffer;
	suspendEgl = suspend;
	resumeEgl = resume;
	const bool initializePython = !Py_IsInitialized();
	if (initializePython)
		Py_Initialize();
	{
		IsolatedTuxtxtApp teletext;
		using RestoreStatus = IsolatedTuxtxtApp::FramebufferRestoreStatus;
		teletext.resetPid();
		const std::thread::id mainThread = std::this_thread::get_id();
		int closed = 0;
		std::vector<RestoreStatus> restoration;
		assert(teletext.framebufferRestoreStatus() == RestoreStatus::notStarted);
		teletext.appClosed.connect([&]() {
			assert(std::this_thread::get_id() == mainThread);
			restoration.push_back(teletext.framebufferRestoreStatus());
			record(Event::closed);
			++closed;
		});

		failThreadCreation = true;
		assert(teletext.startUi() == 0);
		assert(!failThreadCreation && closed == 1);
		assert(restoration.back() == RestoreStatus::noDetectedErrors);
		assert((events == std::vector<Event>{
			Event::framebufferLock, Event::lcdLock, Event::lcdUnlock, Event::lcdUpdate,
			Event::framebufferUnlock, Event::closed}));
		events.clear();

		for (int cycle = 0; cycle < 2; ++cycle) {
			{
				std::lock_guard<std::mutex> guard(mutex);
				workerStarted = false;
				finishWorker = false;
			}
			assert(teletext.startUi() == 0);
			assert(teletext.framebufferRestoreStatus() == RestoreStatus::pending);
			{
				std::unique_lock<std::mutex> lock(mutex);
				assert(changed.wait_for(lock, std::chrono::seconds(5), [] { return workerStarted; }));
				assert(workerThread != mainThread);
				assert((events == std::vector<Event>{Event::framebufferLock, Event::lcdLock, Event::uiStart}));
			}
			whileOpen();
			assert(teletext.startUi() == -1);
			{
				std::lock_guard<std::mutex> guard(mutex);
				finishWorker = true;
			}
			changed.notify_one();
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
			while (closed != cycle + 2 && std::chrono::steady_clock::now() < deadline)
				app.iterate(50);
			assert(closed == cycle + 2);
			assert(restoration.back() == RestoreStatus::noDetectedErrors);
			assert((events == std::vector<Event>{
				Event::framebufferLock, Event::lcdLock, Event::uiStart, Event::uiEnd,
				Event::lcdUnlock, Event::lcdUpdate, Event::framebufferUnlock, Event::closed}));
			events.clear();
		}
	}
	if (initializePython)
		Py_Finalize();
	suspendEgl = {};
	resumeEgl = {};
	assert(!lockedFramebuffer);
	useRetainedFramebuffer = false;
	std::fprintf(stderr, "[EGL test] real teletext wrapper with simulated devices passed\n");
}

void testTuxtxtRestoreFailure()
{
	assert(!lockedFramebuffer && !useRetainedFramebuffer);
	const bool initializePython = !Py_IsInitialized();
	if (initializePython)
		Py_Initialize();
	{
		IsolatedTuxtxtApp teletext;
		using RestoreStatus = IsolatedTuxtxtApp::FramebufferRestoreStatus;
		int closed = 0;
		teletext.appClosed.connect([&]() {
			++closed;
			assert(teletext.framebufferRestoreStatus() == RestoreStatus::restoreFailed);
		});
		suspendEgl = []() {};
		resumeEgl = []() {};
		failRestoration = true;
		failThreadCreation = true;
		assert(teletext.startUi() == 0);
		assert(closed == 1 && !failThreadCreation);
		failRestoration = false;
		events.clear();
	}
	if (initializePython)
		Py_Finalize();
	suspendEgl = {};
	resumeEgl = {};
}

void testTuxtxtSuspendFailure()
{
	assert(!lockedFramebuffer && !useRetainedFramebuffer);
	const bool initializePython = !Py_IsInitialized();
	if (initializePython)
		Py_Initialize();
	{
		IsolatedTuxtxtApp teletext;
		using RestoreStatus = IsolatedTuxtxtApp::FramebufferRestoreStatus;
		int closed = 0;
		teletext.appClosed.connect([&]() {
			++closed;
			assert(teletext.framebufferRestoreStatus() == RestoreStatus::graphicsSuspendFailed);
		});
		assert(events.empty());
		assert(teletext.startUi() == 0);
		assert(closed == 1 && events.empty());
	}
	if (initializePython)
		Py_Finalize();
}

void testTuxtxtLockFailure()
{
	assert(!lockedFramebuffer && !useRetainedFramebuffer);
	const bool initializePython = !Py_IsInitialized();
	if (initializePython)
		Py_Initialize();
	{
		IsolatedTuxtxtApp teletext;
		using RestoreStatus = IsolatedTuxtxtApp::FramebufferRestoreStatus;
		int closed = 0;
		teletext.appClosed.connect([&]() {
			++closed;
			assert(teletext.framebufferRestoreStatus() == RestoreStatus::lockFailed);
			record(Event::closed);
		});
		failLock = true;
		assert(teletext.startUi() == 0);
		assert(closed == 1);
		assert((events == std::vector<Event>{Event::framebufferLock, Event::closed}));
		failLock = false;
		events.clear();
	}
	if (initializePython)
		Py_Finalize();
}
