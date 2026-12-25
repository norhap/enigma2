#include <lib/base/eerror.h>
#include <lib/gdi/egl/platform/vuplus/vupl_window_provider.h>

#include <eglvuplus.h>

VuplWindowProvider::~VuplWindowProvider()
{
	if (m_window)
		eWarning("[VuplWindowProvider] destroyed without suspending the native window");
	if (m_platformAttempted)
		eWarning("[VuplWindowProvider] platform ownership retained; cleanup is not validated");
}

bool VuplWindowProvider::init(int width, int height)
{
	if (width <= 0 || height <= 0) {
		eWarning("[VuplWindowProvider] invalid window size %dx%d", width, height);
		return false;
	}
	if (m_platformAttempted && !m_platformReady) {
		eWarning("[VuplWindowProvider] platform initialization previously failed; ownership is uncertain");
		return false;
	}
	if (m_windowCreateFailed) {
		eWarning("[VuplWindowProvider] window creation previously failed; ownership is uncertain");
		return false;
	}
	if (m_platformReady && (width != m_width || height != m_height)) {
		eWarning("[VuplWindowProvider] platform resizing is not validated");
		return false;
	}
	if (m_window)
		return true;
	if (!m_platformAttempted) {
		float aspect = 1.0f;
		m_platformAttempted = true;
		if (VUGLES_InitPlatformAndDefaultDisplay("enigma2", &aspect, width, height) != vuInitSuccess) {
			eWarning("[VuplWindowProvider] platform initialization failed");
			return false;
		}
		m_platformReady = true;
		m_width = width;
		m_height = height;
	}
	if (!m_platform) {
		if (m_registrationAttempted) {
			eWarning("[VuplWindowProvider] registration previously failed; ownership is uncertain");
			return false;
		}
		m_registrationAttempted = true;
		VUGLES_RegisterDisplayPlatform(&m_platform);
		if (!m_platform) {
			eWarning("[VuplWindowProvider] display registration returned no handle");
			return false;
		}
	}
	VUGLES_NativeWindowInfo info;
	VUGLES_GetDefaultNativeWindowInfo(&info);
	info.width = width;
	info.height = height;
	info.x = 0;
	info.y = 0;
	info.stretch = true;
	m_window = VUGLES_CreateNativeWindow(&info);
	if (!m_window) {
		m_windowCreateFailed = true;
		eWarning("[VuplWindowProvider] native window creation failed; ownership is uncertain");
		return false;
	}
	return true;
}

bool VuplWindowProvider::suspend()
{
	if (m_window) {
		VUGLES_DestroyNativeWindow(m_window);
		m_window = nullptr;
	}
	return true;
}

EGLNativeDisplayType VuplWindowProvider::getNativeDisplay()
{
	return EGL_DEFAULT_DISPLAY;
}

EGLNativeWindowType VuplWindowProvider::getNativeWindow()
{
	return (EGLNativeWindowType)m_window;
}
