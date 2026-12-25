#include "test_gfbdc_shims.h"
#undef eAutoInitPtr
#undef gFBDC
#undef fbClass

#include <cassert>
#include <cstdio>
#include <cstring>

#if defined(NDEBUG) || defined(ENABLE_GLES_SHADERS) || defined(CONFIG_ION) || defined(CONFIG_HISILICON_FB)
#error "This diagnostic requires assertions and a non-ION, non-GLES host build"
#endif

void testFramebufferFixedInfoFailure(bool duringResize);

int main(int argc, char **argv)
{
	if (argc != 2) {
		std::fprintf(stderr, "Usage: %s normal|startup|resize\n", argv[0]);
		return 2;
	}
	if (!std::strcmp(argv[1], "startup") || !std::strcmp(argv[1], "resize")) {
		testFramebufferFixedInfoFailure(!std::strcmp(argv[1], "resize"));
		return 2;
	}
	if (std::strcmp(argv[1], "normal")) {
		std::fprintf(stderr, "Unknown diagnostic mode: %s\n", argv[1]);
		return 2;
	}

	assert(!gAccel::getInstance() && !TestFramebuffer::live());
	ePtr<gMainDC> current;
	assert(gMainDC::getInstance(current) == -1);
	{
		ePtr<IsolatedgFBDC> framebuffer = new IsolatedgFBDC(false);
		assert(TestFramebuffer::live() == 1);
		assert(framebuffer->size() == eSize(720, 576));
		framebuffer->setResolution(720, 480);
		assert(framebuffer->size() == eSize(720, 480));
	}
	assert(!TestFramebuffer::live());
	assert(gMainDC::getInstance(current) == -1);
	std::fprintf(stderr, "[fb test] non-GLES framebuffer initialization and resize passed\n");
	return 0;
}
