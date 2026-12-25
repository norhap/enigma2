#ifndef __gfbdc_h
#define __gfbdc_h

#include "fb.h"
#include "gpixmap.h"
#include "gmaindc.h"

#ifndef SWIG
class gFBDC: public gMainDC
{
	fbClass *fb;
	int brightness, gamma, alpha;
	gUnmanagedSurface surface;
	gUnmanagedSurface surface_back;
	unsigned char ramp[256], rampalpha[256]; // RGB ramp 0..255
	void exec(const gOpcode *opcode);
	void calcRamp();
	void setPalette();
public:
	void setResolution(int xres, int yres, int bpp = 32);
	void reloadSettings();
	void setAlpha(int alpha);
	void setBrightness(int brightness);
	void setGamma(int gamma);

	int getAlpha() const { return alpha; }
	int getBrightness() const { return brightness; }
	int getGamma() const { return gamma; }

	int haveDoubleBuffering() const { return surface_back.data_phys != 0; }

	void saveSettings();

#ifdef ENABLE_GLES_SHADERS
	// Render-thread only, after EGL/native-window teardown and exclusive handover.
	bool presentEGLFallback(const gUnmanagedSurface &source);
#endif
	gFBDC();
	// Experimental: retain the framebuffer without publishing a main DC.
	// The caller must prevent another fbClass from existing concurrently and
	// keep this object alive while any framebuffer user exists.
	explicit gFBDC(bool registerAsMain);
	virtual ~gFBDC();
	int islocked() const { return fb->islocked(); }
};

#ifdef ENABLE_GLES_SHADERS
class gEGLDC;
class gEGLTrialNotifier;
class gEGLTrialStopSignal;
class INativeWindowProvider;

enum class EGLFramebufferTrialStartResult
{
	outputNotEmpty, preparationFailed, selected, mainPresent,
	invalidState, failedStopped, cleanupPending
};

// Before graphics initialization, select an unpublished auto-initialized
// framebuffer for this process. Call only while startup is serialized.
bool prepareEGLFramebufferAutoInit();
// After automatic initialization, obtain the retained framebuffer dimensions.
// The caller must serialize this with framebuffer initialization and teardown.
bool getEGLFramebufferAutoInitSize(eSize &size);
// Create an unpublished supervised DC sized to the retained framebuffer.
// The caller must serialize framebuffer initialization, mode changes and
// teardown, and satisfy createSupervisedSoftwareDC's lifetime requirements.
// The output must be empty and remains unchanged on failure.
bool createEGLFramebufferTrialDC(gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out);
bool createEGLFramebufferDirectDC(gEGLTrialStopSignal &stopSignal, ePtr<gEGLDC> &out);
// Serialized startup only, after independently establishing safe display
// ownership. Once preparation succeeds, out retains the candidate for every
// result, including failure. Keep the candidate, provider, controller and
// notifier alive while cleanup is pending. A stopped failure does not prove
// display release, and selected does not mean a frame has been presented.
// For startup cleanupPending, retry candidate->stop() on the render thread;
// stopAsMain() only applies after successful main registration.
EGLFramebufferTrialStartResult startEGLFramebufferTrial(gRC &rc, INativeWindowProvider &provider,
	gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out);
EGLFramebufferTrialStartResult startEGLFramebufferDirect(gRC &rc, INativeWindowProvider &provider,
	gEGLTrialStopSignal &stopSignal, ePtr<gEGLDC> &out);
#endif
#endif
#ifdef HAVE_OSDANIMATION
void setAnimation_current(int a);
void setAnimation_speed(int speed);
void setAnimation_current_listbox(int a);
#endif
#endif
