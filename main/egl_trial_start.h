#pragma once

#include <lib/gdi/gfbdc.h>
#include <atomic>
#include <functional>
#include <memory>

class gEGLDC;
class gEGLTrialChannel;
class gEGLTrialNotifier;
class gEGLTrialStopSignal;
class gRC;
class INativeWindowProvider;

// Before graphics initialization; out must be empty and must outlive pending cleanup.
EGLFramebufferTrialStartResult initializeEGLTrialGraphics(
	INativeWindowProvider &provider, gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out);
EGLFramebufferTrialStartResult initializeEGLDirectGraphics(
	INativeWindowProvider &provider, gEGLTrialStopSignal &stopSignal, ePtr<gEGLDC> &out);

enum class EGLTrialShutdownStatus {
	queued, running, unavailable, cancelled, stopFailed, releaseRefused, releaseCallsReturned
};

std::shared_ptr<std::atomic<EGLTrialShutdownStatus>> requestEGLTrialShutdown(
	gRC &rc, ePtr<gEGLDC> candidate, std::function<bool()> release);

class EGLTrialApproval
{
	bool m_acknowledged = false;
	bool m_approved = false;

public:
	enum class Result { pending, approved, failed };
	Result poll(gRC &rc, gEGLTrialChannel &channel, gEGLDC &dc);
};
