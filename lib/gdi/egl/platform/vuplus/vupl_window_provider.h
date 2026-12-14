#pragma once

#include <lib/gdi/egl/inative_window_provider.h>

class VuplWindowProvider : public INativeWindowProvider
{
	void *m_window = nullptr;
	void *m_platform = nullptr;
	bool m_platformAttempted = false;
	bool m_platformReady = false;
	bool m_registrationAttempted = false;
	bool m_windowCreateFailed = false;
	int m_width = 0;
	int m_height = 0;

public:
	VuplWindowProvider() = default;
	VuplWindowProvider(const VuplWindowProvider &) = delete;
	VuplWindowProvider &operator=(const VuplWindowProvider &) = delete;
	~VuplWindowProvider() override;
	bool init(int width, int height) override;
	bool suspend() override;
	EGLNativeDisplayType getNativeDisplay() override;
	EGLNativeWindowType getNativeWindow() override;
};
