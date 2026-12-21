#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/gdi/grc.h>

#include <cassert>
#include <cstdio>

#ifdef NDEBUG
#error "Isolated EGL initialization tests require assertions"
#endif

void testEglNative(gRC &rc);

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
}

void testIsolatedGraphicsInit()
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
	testEglNative(*rc);

	eInit::setRunlevel(eAutoInitNumbers::graphic - 1);
	assert(prerequisiteActive && !gRC::getInstance());
	eInit::setRunlevel(-1);
	assert(!prerequisiteActive && !gRC::getInstance());
	std::fprintf(stderr, "[EGL test] isolated eInit and real gRC lifecycle passed\n");
}
