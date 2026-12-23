#pragma once

#include <lib/gdi/gfbdc.h>

class gEGLDC;
class gEGLTrialChannel;
class gEGLTrialNotifier;
class gRC;
class INativeWindowProvider;

// Before graphics initialization; out must be empty and must outlive pending cleanup.
EGLFramebufferTrialStartResult initializeEGLTrialGraphics(
	INativeWindowProvider &provider, gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out);

class EGLTrialApproval
{
	bool m_acknowledged = false;
	bool m_approved = false;

public:
	enum class Result { pending, approved, failed };
	Result poll(gRC &rc, gEGLTrialChannel &channel, gEGLDC &dc);
};
