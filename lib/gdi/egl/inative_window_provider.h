#pragma once

#include <EGL/egl.h>

class INativeWindowProvider
{
public:
	virtual ~INativeWindowProvider() = default;
	virtual bool init(int width, int height) = 0;
	virtual EGLNativeDisplayType getNativeDisplay() = 0;
	virtual EGLNativeWindowType getNativeWindow() = 0;
	// Release the native window only after EGL is closed. Must be safe to
	// retry, including after a partially failed init.
	virtual bool suspend() = 0;
	// Window destruction alone does not necessarily release display ownership.
	virtual bool allowsFramebufferFallback() const { return false; }
};
