#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/gdi/accel.h>
#include <lib/gdi/grc.h>
#include <lib/gdi/gmaindc.h>

#include <cassert>
#include <cstdio>

#ifdef NDEBUG
#error "Isolated EGL initialization tests require assertions"
#endif

void testEglNative(gRC &rc, bool testWrapper);
void testInitializedFramebufferWithEgl(gRC &rc);
void testOwnedSurfaceWithInitializedAccelerator(gRC &rc);
void testSupervisedOwnedSurfaceWithInitializedAccelerator(gRC &rc, bool rejectResolution);
void testSupervisedFramebufferPreparation(bool available);
void testFramebufferTrialSelectionFailures(gRC &rc, bool framebufferAvailable);
void testRetainedSupervisedStartup(gRC &rc, const char *scenario);
void testMainTrialGraphicsInitialization(const char *scenario);
bool prepareIsolatedEGLFramebufferAutoInit();
bool getIsolatedEGLFramebufferAutoInitSize(eSize &size);
void startRetainedFramebufferForTest();
void stopRetainedFramebufferForTest();
bool testFramebufferIsLive();

namespace
{
bool prerequisiteActive = false;

struct MockPrerequisite
{
	MockPrerequisite()
	{
		assert(!prerequisiteActive && !gRC::getInstance());
		prerequisiteActive = true;
	}

	~MockPrerequisite()
	{
		assert(prerequisiteActive && !gRC::getInstance());
		prerequisiteActive = false;
	}
};

struct RetainedFramebufferPrerequisite
{
	RetainedFramebufferPrerequisite()
	{
		startRetainedFramebufferForTest();
		assert(testFramebufferIsLive() && !gRC::getInstance());
	}

	~RetainedFramebufferPrerequisite()
	{
		assert(testFramebufferIsLive() && !gRC::getInstance());
		stopRetainedFramebufferForTest();
	}
};
}

void testIsolatedMainTrialStartup(const char *scenario)
{
	assert(!gAccel::getInstance() && !testFramebufferIsLive() && !gRC::getInstance());
	eAutoInitP0<gAccel> acceleration(eAutoInitNumbers::graphic - 2, "isolated graphics accelerator");
	eAutoInitP0<RetainedFramebufferPrerequisite> prerequisite(
		eAutoInitNumbers::graphic - 1, "retained framebuffer with simulated device");
	eAutoInitPtr<gRC> render(eAutoInitNumbers::graphic, "isolated gRC");
	eInit init;
	testMainTrialGraphicsInitialization(scenario);
	assert(gAccel::getInstance() && testFramebufferIsLive() && gRC::getInstance());
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	eInit::setRunlevel(-1);
	assert(!gAccel::getInstance() && !testFramebufferIsLive() && !gRC::getInstance());
	std::fprintf(stderr, "[EGL main trial] isolated initialization passed: %s\n", scenario);
}

void testIsolatedRetainedSupervisedStartup(const char *scenario)
{
	assert(!gAccel::getInstance() && !testFramebufferIsLive() && !gRC::getInstance());
	assert(prepareIsolatedEGLFramebufferAutoInit());
	eAutoInitP0<gAccel> acceleration(eAutoInitNumbers::graphic - 2, "isolated graphics accelerator");
	eAutoInitP0<RetainedFramebufferPrerequisite> prerequisite(
		eAutoInitNumbers::graphic - 1, "retained framebuffer with simulated device");
	eAutoInitPtr<gRC> render(eAutoInitNumbers::graphic, "isolated gRC");
	eInit init;
	eInit::setRunlevel(eAutoInitNumbers::graphic);
	assert(gAccel::getInstance() && testFramebufferIsLive() && gRC::getInstance());
	testRetainedSupervisedStartup(*gRC::getInstance(), scenario);
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
	assert(gAccel::getInstance() && testFramebufferIsLive() && !gRC::getInstance());
	eInit::setRunlevel(eAutoInitNumbers::graphic - 2);
	assert(gAccel::getInstance() && !testFramebufferIsLive());
	eInit::setRunlevel(-1);
	assert(!gAccel::getInstance());
	std::fprintf(stderr, "[EGL retained] isolated graphics teardown passed\n");
}

void testIsolatedGraphicsInit()
{
	{
		assert(!gRC::getInstance() && !prerequisiteActive);
		eAutoInitP0<MockPrerequisite> prerequisite(eAutoInitNumbers::graphic - 1, "mock prerequisite");
		eAutoInitPtr<gRC> render(eAutoInitNumbers::graphic, "isolated gRC");
		eInit init;

		eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
		assert(prerequisiteActive && !gRC::getInstance());
		eInit::setRunlevel(eAutoInitNumbers::graphic);
		gRC *rc = gRC::getInstance();
		assert(prerequisiteActive && rc);
		assert(!prepareIsolatedEGLFramebufferAutoInit());
		testFramebufferTrialSelectionFailures(*rc, false);
		testEglNative(*rc, false);

		eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
		assert(prerequisiteActive && !gRC::getInstance());
		eInit::setRunlevel(-1);
		assert(!prerequisiteActive && !gRC::getInstance());
		std::fprintf(stderr, "[EGL test] isolated eInit and real gRC lifecycle passed\n");
	}

	{
		assert(prepareIsolatedEGLFramebufferAutoInit());
		eAutoInitP0<RetainedFramebufferPrerequisite> prerequisite(
			eAutoInitNumbers::graphic - 1, "retained framebuffer with simulated device");
		eAutoInitPtr<gRC> render(eAutoInitNumbers::graphic, "isolated gRC");
		eInit init;
		ePtr<gMainDC> current;

		eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
		assert(testFramebufferIsLive() && !gRC::getInstance());
		assert(gMainDC::getInstance(current) == -1);
		eSize framebufferSize;
		assert(getIsolatedEGLFramebufferAutoInitSize(framebufferSize) && framebufferSize == eSize(720, 576));
		eInit::setRunlevel(eAutoInitNumbers::graphic);
		gRC *rc = gRC::getInstance();
		assert(testFramebufferIsLive() && rc);
		testInitializedFramebufferWithEgl(*rc);

		eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
		assert(testFramebufferIsLive() && !gRC::getInstance());
		assert(gMainDC::getInstance(current) == -1);
		eInit::setRunlevel(-1);
		assert(!testFramebufferIsLive() && !gRC::getInstance());
		assert(!getIsolatedEGLFramebufferAutoInitSize(framebufferSize));
		std::fprintf(stderr, "[EGL test] isolated initialized framebuffer and EGL lifecycle passed\n");
	}

	{
		assert(!gAccel::getInstance() && !testFramebufferIsLive() && !gRC::getInstance());
		eAutoInitP0<gAccel> acceleration(eAutoInitNumbers::graphic - 2, "isolated graphics accelerator");
		eAutoInitP0<RetainedFramebufferPrerequisite> prerequisite(
			eAutoInitNumbers::graphic - 1, "retained framebuffer with simulated device");
		eAutoInitPtr<gRC> render(eAutoInitNumbers::graphic, "isolated gRC");
		eInit init;
		ePtr<gMainDC> current;

		eInit::setRunlevel(eAutoInitNumbers::graphic - 2);
		assert(gAccel::getInstance() && !testFramebufferIsLive() && !gRC::getInstance());
		testSupervisedFramebufferPreparation(false);
		eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
		assert(gAccel::getInstance() && testFramebufferIsLive() && !gRC::getInstance());
		assert(gMainDC::getInstance(current) == -1);
		testSupervisedFramebufferPreparation(true);
		eInit::setRunlevel(eAutoInitNumbers::graphic);
		assert(gAccel::getInstance() && testFramebufferIsLive() && gRC::getInstance());
		testOwnedSurfaceWithInitializedAccelerator(*gRC::getInstance());
		testSupervisedOwnedSurfaceWithInitializedAccelerator(*gRC::getInstance(), true);
		testSupervisedOwnedSurfaceWithInitializedAccelerator(*gRC::getInstance(), false);
		testFramebufferTrialSelectionFailures(*gRC::getInstance(), true);

		eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
		assert(gAccel::getInstance() && testFramebufferIsLive() && !gRC::getInstance());
		assert(gMainDC::getInstance(current) == -1);
		eInit::setRunlevel(eAutoInitNumbers::graphic - 2);
		assert(gAccel::getInstance() && !testFramebufferIsLive() && !gRC::getInstance());
		testSupervisedFramebufferPreparation(false);
		eInit::setRunlevel(-1);
		assert(!gAccel::getInstance() && !testFramebufferIsLive() && !gRC::getInstance());
		std::fprintf(stderr, "[EGL test] isolated accelerator framebuffer and EGL shutdown order passed\n");
	}
}
