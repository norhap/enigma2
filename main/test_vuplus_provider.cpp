#include <lib/gdi/egl/platform/vuplus/vuplus_nxpl_abi.h>
#include <lib/gdi/egl/platform/vuplus/vuplus_window_provider.h>

#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef NDEBUG
#error "Vu+ provider tests require assertions"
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
bool failJoin = false;
bool failWindow = false;
int platformToken;
int windowToken;
}

extern "C" NEXUS_Error NxClient_Join(const void *settings)
{
	assert(!settings);
	events.push_back("join");
	return failJoin ? 1 : 0;
}

extern "C" void NxClient_Uninit(void)
{
	events.push_back("uninit");
}

extern "C" void NXPL_RegisterNexusDisplayPlatform(NXPL_PlatformHandle *handle, NEXUS_DISPLAYHANDLE display)
{
#ifdef NXPL_LINK_STUB
	eglGetDisplay(EGL_DEFAULT_DISPLAY);
#endif
	assert(!display);
	events.push_back("register");
	*handle = &platformToken;
}

extern "C" void NXPL_UnregisterNexusDisplayPlatform(NXPL_PlatformHandle handle)
{
	assert(handle == &platformToken);
	events.push_back("unregister");
}

extern "C" void NXPL_GetDefaultNativeWindowInfoEXT(NXPL_NativeWindowInfoEXT *info)
{
	events.push_back("defaults");
	std::memset(info, 0, sizeof(*info));
	info->magic = 0x1234;
}

extern "C" void *NXPL_CreateNativeWindowEXT(const NXPL_NativeWindowInfoEXT *info)
{
	events.push_back("create");
	assert(info->width == 1920 && info->height == 1080);
	assert(info->x == 0 && info->y == 0 && info->stretch);
	assert(info->clientID == 0 && info->zOrder == 0 && info->magic == 0x1234);
	return failWindow ? nullptr : &windowToken;
}

extern "C" void NXPL_DestroyNativeWindow(void *window)
{
	assert(window == &windowToken);
	events.push_back("destroy");
}

#ifndef NXPL_LINK_STUB
int main()
{
	unsetenv("E2EGL_VUPLUS_RELEASE_NXPL");
	unsetenv("E2EGL_VUPLUS_UNINIT_NEXUS");
	{
		VuplusWindowProvider provider;
		assert(!provider.init(0, 1080) && events.empty());
		failJoin = true;
		assert(!provider.init(1920, 1080));
		assert(provider.suspend());
		assert(!provider.allowsFramebufferFallback());
		failJoin = false;
		failWindow = true;
		assert(!provider.init(1920, 1080));
		assert(provider.suspend());
		failWindow = false;
		assert(provider.init(1920, 1080));
		assert(provider.getNativeDisplay() == EGL_DEFAULT_DISPLAY);
		assert(provider.getNativeWindow() == (EGLNativeWindowType)&windowToken);
		assert(provider.init(1920, 1080));
		assert(!provider.init(1280, 720));
		assert(provider.suspend() && provider.suspend());
		assert(!provider.allowsFramebufferFallback());
		assert(provider.getNativeWindow() == (EGLNativeWindowType)0);
		assert(provider.init(1920, 1080));
		assert(provider.suspend());
	}
	assert((events == std::vector<std::string>{
		"join", "join", "register", "defaults", "create", "defaults", "create",
		"destroy", "defaults", "create", "destroy"}));

	events.clear();
	setenv("E2EGL_VUPLUS_RELEASE_NXPL", "1", 1);
	setenv("E2EGL_VUPLUS_UNINIT_NEXUS", "1", 1);
	{
		VuplusWindowProvider provider;
		assert(provider.init(1920, 1080));
		assert(provider.suspend());
	}
	assert((events == std::vector<std::string>{
		"join", "register", "defaults", "create", "destroy", "unregister", "uninit"}));

	events.clear();
	{
		VuplusWindowProvider provider;
		assert(provider.init(1920, 1080));
	}
	assert((events == std::vector<std::string>{"join", "register", "defaults", "create"}));
	unsetenv("E2EGL_VUPLUS_RELEASE_NXPL");
	unsetenv("E2EGL_VUPLUS_UNINIT_NEXUS");

	events.clear();
	{
		VuplusWindowProvider provider;
		assert(provider.init(1920, 1080));
		assert(!provider.releaseForProcessExit());
		setenv("E2EGL_VUPLUS_RELEASE_NXPL", "1", 1);
		assert(!provider.releaseForProcessExit());
		setenv("E2EGL_VUPLUS_UNINIT_NEXUS", "1", 1);
		assert(!provider.releaseForProcessExit());
		assert(provider.suspend());
		assert(provider.releaseForProcessExit());
		assert(provider.releaseForProcessExit());
		assert(!provider.allowsFramebufferFallback());
	}
	assert((events == std::vector<std::string>{
		"join", "register", "defaults", "create", "destroy", "unregister", "uninit"}));
	unsetenv("E2EGL_VUPLUS_RELEASE_NXPL");
	unsetenv("E2EGL_VUPLUS_UNINIT_NEXUS");
	return 0;
}
#endif
