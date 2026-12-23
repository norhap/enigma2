#include "egl_trial_start.h"

#include <lib/base/eerror.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/gdi/egl/gegl_dc.h>
#include <lib/gdi/egl/gegl_trial_channel.h>
#include <lib/gdi/grc.h>

#ifndef E2_TEST_APPROVAL_PROVIDED
EGLTrialApproval::Result EGLTrialApproval::poll(gRC &rc, gEGLTrialChannel &channel, gEGLDC &dc)
{
	if (m_approved)
		return Result::approved;
	Result result = Result::pending;
	rc.invoke([&]() {
		if (!m_acknowledged) {
			const auto acknowledgment = channel.checkAcknowledgment();
			if (acknowledgment == gEGLTrialChannel::Acknowledgment::failed) {
				result = Result::failed;
				return;
			}
			if (acknowledgment == gEGLTrialChannel::Acknowledgment::pending)
				return;
			m_acknowledged = true;
		}
		const auto approval = dc.approveTeletextForTrial(channel);
		if (approval == gEGLDC::TeletextApproval::failed)
			result = Result::failed;
		else if (approval == gEGLDC::TeletextApproval::approved) {
			m_approved = true;
			result = Result::approved;
		}
	});
	return result;
}
#endif

EGLFramebufferTrialStartResult initializeEGLTrialGraphics(
	INativeWindowProvider &provider, gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out)
{
	if (out) {
		eWarning("[EGL trial] graphics candidate must be empty");
		return EGLFramebufferTrialStartResult::outputNotEmpty;
	}
	if (!prepareEGLFramebufferAutoInit())
		return EGLFramebufferTrialStartResult::preparationFailed;
	eInit::setRunlevel(eAutoInitNumbers::graphic);
	gRC *rc = gRC::getInstance();
	if (!rc) {
		eWarning("[EGL trial] graphics controller is unavailable");
		return EGLFramebufferTrialStartResult::invalidState;
	}
	return startEGLFramebufferTrial(*rc, provider, notifier, out);
}
