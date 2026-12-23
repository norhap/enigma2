#include <lib/base/eerror.h>
#include <lib/gdi/egl/platform/vuplus/vuplus_nxpl_abi.h>
#include <lib/gdi/egl/platform/vuplus/vuplus_window_provider.h>

#include <cstdlib>

// Adapted from openATV's VuplusWindowProvider.
static bool enabled(const char *name)
{
	const char *value = std::getenv(name);
	return value && *value && *value != '0';
}

VuplusWindowProvider::~VuplusWindowProvider()
{
	if (m_window) {
		eWarning("[VuplusWindowProvider] destroyed without suspending the native window");
		return;
	}
	if (!enabled("E2EGL_VUPLUS_RELEASE_NXPL"))
		return;
	if (m_registered)
		NXPL_UnregisterNexusDisplayPlatform(m_platform);
	if (m_joined && enabled("E2EGL_VUPLUS_UNINIT_NEXUS"))
		NxClient_Uninit();
}

bool VuplusWindowProvider::init(int width, int height)
{
	if (width <= 0 || height <= 0) {
		eWarning("[VuplusWindowProvider] invalid window size %dx%d", width, height);
		return false;
	}
	if (m_window) {
		if (width == m_width && height == m_height)
			return true;
		eWarning("[VuplusWindowProvider] suspend EGL before changing window size");
		return false;
	}
	if (!m_joined) {
		const NEXUS_Error error = NxClient_Join(nullptr);
		if (error) {
			eWarning("[VuplusWindowProvider] NxClient_Join failed: %u", error);
			return false;
		}
		m_joined = true;
	}
	if (!m_registered) {
		NXPL_RegisterNexusDisplayPlatform(&m_platform, nullptr);
		m_registered = true;
	}
	NXPL_NativeWindowInfoEXT info;
	NXPL_GetDefaultNativeWindowInfoEXT(&info);
	info.x = 0;
	info.y = 0;
	info.width = width;
	info.height = height;
	info.stretch = true;
	info.clientID = 0;
	info.zOrder = 0;
	m_window = NXPL_CreateNativeWindowEXT(&info);
	if (!m_window) {
		eWarning("[VuplusWindowProvider] failed to create window for %dx%d", width, height);
		return false;
	}
	m_width = width;
	m_height = height;
	return true;
}

bool VuplusWindowProvider::suspend()
{
	if (m_window) {
		NXPL_DestroyNativeWindow(m_window);
		m_window = nullptr;
	}
	m_width = 0;
	m_height = 0;
	return true;
}

bool VuplusWindowProvider::releaseForProcessExit()
{
	if (m_window || !enabled("E2EGL_VUPLUS_RELEASE_NXPL") ||
		!enabled("E2EGL_VUPLUS_UNINIT_NEXUS"))
		return false;
	if (m_registered) {
		NXPL_UnregisterNexusDisplayPlatform(m_platform);
		m_registered = false;
		m_platform = nullptr;
	}
	if (m_joined) {
		NxClient_Uninit();
		m_joined = false;
	}
	eWarning("[VuplusWindowProvider] shutdown calls returned; display ownership remains unconfirmed");
	return true;
}

EGLNativeDisplayType VuplusWindowProvider::getNativeDisplay()
{
	return EGL_DEFAULT_DISPLAY;
}

EGLNativeWindowType VuplusWindowProvider::getNativeWindow()
{
	return (EGLNativeWindowType)m_window;
}
