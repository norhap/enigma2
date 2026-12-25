#include <eglvuplus.h>
#include <lib/gdi/egl/platform/vuplus/vupl_window_provider.h>

#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef NDEBUG
#error "Vu+ libvupl provider tests require assertions"
#endif

int debugLvl = 5;
void eDebugImpl(int, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	std::vfprintf(stderr, format, args);
	std::fputc('\n', stderr);
	va_end(args);
}

namespace
{
std::vector<std::string> events;
bool failInit = false;
bool failRegister = false;
bool failCreate = false;
int platformToken;
int windowToken;
}

extern "C" vuInitResult VUGLES_InitPlatformAndDefaultDisplay(const char *name, float *aspect, uint32_t width, uint32_t height)
{
	assert(std::strcmp(name, "enigma2") == 0 && aspect);
	assert(width == 1920 && height == 1080);
	events.push_back("init");
	return failInit ? vuInitFailed : vuInitSuccess;
}

extern "C" void VUGLES_RegisterDisplayPlatform(VUGLES_PlatformHandle *handle)
{
	events.push_back("register");
	*handle = failRegister ? nullptr : &platformToken;
}

extern "C" void VUGLES_GetDefaultNativeWindowInfo(VUGLES_NativeWindowInfo *info)
{
	events.push_back("defaults");
	std::memset(info, 0, sizeof(*info));
	info->clientID = 12;
	info->zOrder = 34;
}

extern "C" void *VUGLES_CreateNativeWindow(const VUGLES_NativeWindowInfo *info)
{
	events.push_back("create");
	assert(info->width == 1920 && info->height == 1080);
	assert(info->x == 0 && info->y == 0 && info->stretch);
	assert(info->clientID == 12 && info->zOrder == 34);
	return failCreate ? nullptr : &windowToken;
}

extern "C" void VUGLES_DestroyNativeWindow(void *window)
{
	assert(window == &windowToken);
	events.push_back("destroy");
}

#ifndef VUPL_LINK_STUB
int main()
{
	{
		VuplWindowProvider provider;
		assert(!provider.init(0, 1080) && events.empty());
		failCreate = true;
		assert(!provider.init(1920, 1080));
		assert(provider.suspend());
		failCreate = false;
		assert(!provider.init(1920, 1080));
	}
	assert((events == std::vector<std::string>{"init", "register", "defaults", "create"}));

	events.clear();
	{
		VuplWindowProvider provider;
		assert(provider.init(1920, 1080));
		assert(provider.init(1920, 1080));
		assert(!provider.init(1280, 720));
		assert(!provider.allowsFramebufferFallback());
		assert(provider.getNativeWindow() == (EGLNativeWindowType)&windowToken);
		assert(provider.suspend() && provider.suspend());
		assert(provider.getNativeWindow() == (EGLNativeWindowType)0);
		assert(!provider.init(1280, 720));
		assert(provider.init(1920, 1080));
		assert(provider.suspend());
	}
	assert((events == std::vector<std::string>{
		"init", "register", "defaults", "create", "destroy", "defaults", "create", "destroy"}));

	events.clear();
	failInit = true;
	{
		VuplWindowProvider provider;
		assert(!provider.init(1920, 1080));
		failInit = false;
		assert(!provider.init(1920, 1080));
		assert(provider.suspend());
	}
	assert((events == std::vector<std::string>{"init"}));

	events.clear();
	failRegister = true;
	{
		VuplWindowProvider provider;
		assert(!provider.init(1920, 1080));
		failRegister = false;
		assert(!provider.init(1920, 1080));
		assert(provider.suspend());
	}
	assert((events == std::vector<std::string>{"init", "register"}));
	return 0;
}
#endif
