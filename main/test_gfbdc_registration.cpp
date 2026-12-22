#include "test_gfbdc_shims.h"
#undef eAutoInitPtr
#undef gFBDC
#undef fbClass

#ifdef ENABLE_EGL_NATIVE_TESTS
#include <lib/gdi/egl/gegl_dc.h>
#endif
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef NDEBUG
#error "Framebuffer registration tests require assertions"
#endif

TestFramebuffer *TestFramebuffer::m_instance = nullptr;
int TestFramebuffer::m_live = 0;
bool TestFramebuffer::m_failFixedInfo = false;

TestFramebuffer::TestFramebuffer() : m_data(720 * 576 * 4), lfb(m_data.data())
{
	assert(!m_live);
	++m_live;
	m_instance = this;
	m_cmap.red = m_red;
	m_cmap.green = m_green;
	m_cmap.blue = m_blue;
	m_cmap.transp = m_trans;
}

TestFramebuffer::~TestFramebuffer()
{
	assert(!islocked());
	--m_live;
}

#ifdef ENABLE_EGL_NATIVE_TESTS
bool prepareIsolatedEGLFramebufferAutoInit();
bool getIsolatedEGLFramebufferAutoInitSize(eSize &size);
void testStartFramebufferAutoInit();
void testStopFramebufferAutoInit();
bool testResizeFramebufferAutoInit(int width, int height);

void testFramebufferAutoInitialization(const char *mode)
{
	const bool unpublished = !std::strcmp(mode, "unpublished");
	assert(unpublished || !std::strcmp(mode, "normal"));
	assert(!gAccel::getInstance() && !gRC::getInstance() && !TestFramebuffer::live());
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	eSize size(7, 9);
	assert(!getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(7, 9));
	{
		ePtr<IsolatedgFBDC> existing = new IsolatedgFBDC;
		assert(!prepareIsolatedEGLFramebufferAutoInit());
		existing = nullptr;
	}
	assert(!TestFramebuffer::live() && gMainDC::getInstance(current) == -1);
	if (unpublished) {
		assert(prepareIsolatedEGLFramebufferAutoInit());
		assert(!prepareIsolatedEGLFramebufferAutoInit());
		assert(!getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(7, 9));
	}
	for (int cycle = 0; cycle != 2; ++cycle) {
		testStartFramebufferAutoInit();
		assert(TestFramebuffer::live() == 1);
		if (unpublished) {
			assert(gMainDC::getInstance(current) == -1);
			assert(getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(720, 576));
			assert(testResizeFramebufferAutoInit(720, 480));
			assert(getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(720, 480));
		} else {
			assert(gMainDC::getInstance(current) == 0);
			assert(!getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(7, 9));
		}
		assert(!prepareIsolatedEGLFramebufferAutoInit());
		current = nullptr;
		testStopFramebufferAutoInit();
		assert(!TestFramebuffer::live() && gMainDC::getInstance(current) == -1);
		size = eSize(7, 9);
		assert(!getIsolatedEGLFramebufferAutoInitSize(size) && size == eSize(7, 9));
		assert(!prepareIsolatedEGLFramebufferAutoInit());
	}
	std::fprintf(stderr, "[fb test] simulated automatic framebuffer %s passed\n", mode);
}

void startRetainedFramebufferForTest()
{
	assert(!gAccel::getInstance() && !TestFramebuffer::live());
	testStartFramebufferAutoInit();
	assert(TestFramebuffer::live() == 1);
}

void stopRetainedFramebufferForTest()
{
	testStopFramebufferAutoInit();
}

bool testFramebufferIsLive()
{
	return TestFramebuffer::live() == 1 && TestFramebuffer::getInstance();
}

bool testRetainedFramebufferIsLocked()
{
	return testFramebufferIsLive() && TestFramebuffer::getInstance()->islocked();
}

TestFramebuffer *testLockRetainedFramebuffer()
{
	assert(testFramebufferIsLive());
	TestFramebuffer *framebuffer = TestFramebuffer::getInstance();
	assert(framebuffer->lock() >= 0);
	return framebuffer;
}

void testUnlockRetainedFramebuffer(TestFramebuffer *framebuffer)
{
	assert(testFramebufferIsLive() && framebuffer == TestFramebuffer::getInstance());
	assert(framebuffer->islocked());
	framebuffer->unlock();
}

void testEglWithRetainedFramebuffer(gRC &rc, gPixmap *pixmap, INativeWindowProvider &window)
{
	assert(testFramebufferIsLive());
	TestFramebuffer *retained = TestFramebuffer::getInstance();
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	ePtr<gEGLDC> egl = new gEGLDC(pixmap);
	assert(egl->startAsMain(rc, window) == gEGLDC::MainStartResult::selected);
	assert(testFramebufferIsLive() && TestFramebuffer::getInstance() == retained);
	assert(gMainDC::getInstance(current) == 0 && current.operator->() == egl.operator->());
	current = nullptr;
	assert(egl->stopAsMain(rc) == gEGLDC::MainStopResult::stopped);
	assert(testFramebufferIsLive() && TestFramebuffer::getInstance() == retained);
	assert(gMainDC::getInstance(current) == -1);
}

void testFramebufferRegistration(gRC &rc, gPixmap *pixmap, INativeWindowProvider &window)
{
	assert(!gAccel::getInstance());
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	{
		ePtr<IsolatedgFBDC> framebuffer = new IsolatedgFBDC;
		assert(TestFramebuffer::live() == 1 && TestFramebuffer::getInstance());
		assert(gMainDC::getInstance(current) == 0 && current.operator->() == framebuffer.operator->());
		current = nullptr;
		framebuffer = nullptr;
		assert(TestFramebuffer::live() == 0 && gMainDC::getInstance(current) == -1);
	}
	{
		ePtr<IsolatedgFBDC> framebuffer = new IsolatedgFBDC(false);
		testEglWithRetainedFramebuffer(rc, pixmap, window);
		framebuffer = nullptr;
		assert(TestFramebuffer::live() == 0);
	}
	std::fprintf(stderr, "[EGL test] retained framebuffer registration passed\n");
}
#endif

void testFramebufferFixedInfoFailure(bool duringResize)
{
	assert(!gAccel::getInstance() && !TestFramebuffer::live());
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	if (duringResize) {
		ePtr<IsolatedgFBDC> framebuffer = new IsolatedgFBDC(false);
		TestFramebuffer::failFixedInfo();
		framebuffer->setResolution(1280, 720);
	} else {
		TestFramebuffer::failFixedInfo();
		ePtr<IsolatedgFBDC> framebuffer = new IsolatedgFBDC(false);
	}
	std::abort();
}
