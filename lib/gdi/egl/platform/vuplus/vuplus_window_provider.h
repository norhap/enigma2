#pragma once

#include <lib/gdi/egl/inative_window_provider.h>

// Must outlive the presenter and its last successful stop().
class VuplusWindowProvider : public INativeWindowProvider
{
	void *m_window = nullptr;
	void *m_platform = nullptr;
	bool m_joined = false;
	bool m_registered = false;
	int m_width = 0;
	int m_height = 0;

public:
	VuplusWindowProvider() = default;
	VuplusWindowProvider(const VuplusWindowProvider &) = delete;
	VuplusWindowProvider &operator=(const VuplusWindowProvider &) = delete;
	~VuplusWindowProvider() override;
	bool init(int width, int height) override;
	bool suspend() override;
	bool releaseForProcessExit();
	EGLNativeDisplayType getNativeDisplay() override;
	EGLNativeWindowType getNativeWindow() override;
};
