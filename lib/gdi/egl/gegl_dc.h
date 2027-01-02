#pragma once

#include <lib/gdi/egl/gegl_fallback_presenter.h>
#include <lib/gdi/egl/gselectionmotion.h>
#include <lib/gdi/gmaindc.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

class gEGLTrialChannel;
class gEGLTrialNotifier;
class gEGLTrialStopSignal;
enum class gEGLCpuDraw;

// CPU drawing to a stable, software-owned 32-bit surface, presented through
// EGL or a supplied fallback. Registration as the main DC is explicit.
// Lifecycle calls belong on gRC's render thread, serialized with drawing.
// After suspension, callers must reset painter state and redraw discarded work.
class gEGLDC : public gMainDC
{
	enum class PresentationState { unavailable, egl, fallback };
	enum class TeletextState { idle, suspended, failed };

	gEGLFallbackPresenter m_presenter;
	std::atomic<std::uint64_t> m_drawingGeneration{1};
	std::atomic<bool> m_spinnerActive{false};
	std::atomic<PresentationState> m_presentationState{PresentationState::unavailable};
	std::function<void(bool)> m_readinessObserver;
	std::function<void()> m_presentationFailureObserver;
	std::function<void()> m_resolutionFailureObserver;
	bool m_readinessReported = false;
	bool m_active = false;
	bool m_resolutionRejected = false;
	bool m_scaleSoftwareResolution = false;
	bool m_suspendOnPresentationFailure = false;
	bool m_presentationFailureSuspended = false;
	bool m_gpuFillEnabled = false;
	std::uint64_t m_gpuFillCount = 0;
	bool m_textureSceneEnabled = false;
	bool m_exactBlendEnabled = false;
	bool m_standardBlendEnabled = false;
	bool m_exactBlendReported = false;
	bool m_textureBatchPending = false;
	// The latest drawing in the pending batch was done by the GPU. Animations composed
	// from the scene start only then, as they did when CPU drawing ended the batch.
	bool m_gpuDrewLast = false;
	// Cleared after the first GPU glyph failure; text then returns to the CPU path.
	bool m_glyphLutEnabled = true;
	gRegion m_textureDirty;
	// Drawn by the CPU during the pending batch and not yet uploaded to the scene.
	// It never overlaps m_textureDirty.
	gRegion m_cpuDirty;
	// The area last prepared for CPU drawing, so the glyphs of one text skip the region work.
	gRegion m_cpuDrawArea;
	bool m_cpuDrawReady = false;
	// The same for the clip last added to m_textureDirty.
	gRegion m_sceneDrawArea;
	bool m_sceneDrawReady = false;
	std::uint64_t m_textureBlitCount = 0;
	bool m_windowFadeEnabled = false;
	bool m_windowFadePending = false;
	// The CPU surface still matches the last presented frame.
	bool m_surfacePresented = false;
	bool m_spinnerFlush = false;
	std::uint64_t m_windowFadeCount = 0;
	// Window effect preset from E2EGL_WINDOW_EFFECT, or -1 to keep the plain fade.
	int m_windowEffectPreset = -1;
	bool m_windowEffectPending = false;
	bool m_windowEffectShowing = false;
	eRect m_windowEffectRect;
	// Listbox selection bar, composed on the GPU at the next flush. The before scene is kept by the presenter.
	bool m_selectionPending = false;
	gSelectionMotionSpec m_selectionSpec;
	std::thread::id m_owner;
	std::thread::id m_mainRegistrationOwner;
	INativeWindowProvider *m_mainRegistrationProvider = nullptr;
	bool m_framebufferHandover = false;
	TeletextState m_teletextState = TeletextState::idle;
	bool m_teletextTrialApproved = false;
	std::thread::id m_handoverOwner;
	INativeWindowProvider *m_provider = nullptr;
	gUnmanagedSurface *m_surface = nullptr;
	void *m_data = nullptr;
	int m_width = 0;
	int m_height = 0;
	int m_stride = 0;

	bool validSurface() const;
	bool matchesSurface() const;
	bool onOwnerThread(const char *operation) const;
	void suspendDrawing();
	void resumeDrawing();
	void reportReadiness(bool ready);
	void reportTextureFailure();
	bool syncTextureBatch();
	enum class CpuDraw { none, bounded, unknown };
	// Pixels the CPU can read or write for this opcode. Overwrite means it replaces them all.
	CpuDraw cpuDrawArea(const gOpcode &opcode, gRegion &area, bool &overwrite) const;
	bool prepareCpuOpcode(const gOpcode &opcode);
	// Makes the CPU surface current inside area without ending the pending batch.
	// The kind is only reported by the traffic diagnostics.
	bool prepareCpuDraw(const gRegion &area, bool overwrite, gEGLCpuDraw kind);
	bool uploadCpuDirty();
	// Makes the scene hold the current frame before a GPU draw.
	bool prepareScene(bool fullOverwrite);
	void markSceneDrawn(const gRegion &clip);
	void fillTextBackground(const gRegion &clip) override;
	void scheduleWindowFade(bool showing, const eRect &rect);
	void scheduleSelectionMotion(const gSelectionMotionSpec *spec);
	bool cancelSelectionMotion();
	bool presentNormal(bool retainedScene);
	void updatePresentationState(bool success);
	bool presentWindowFade();
	bool presentWindowEffect();
	void disableWindowFade();

public:
	bool hasGlyphLut() const override;
	bool supportsListboxAnimations() const override;
	bool renderGlyphLut(const ePoint &pos, gPixmap *glyph_mask, const gRegion *textClip, const uint32_t *lut, bool blend) override;
	enum class MainStartResult { selected, mainPresent, invalidState, failedStopped, cleanupPending };
	enum class MainStopResult { stopped, invalidState, cleanupPending, unregisterPending };
	enum class TeletextApproval { pending, approved, failed };

	explicit gEGLDC(gPixmap *pixmap);
	~gEGLDC() override;
	gEGLDC(const gEGLDC &) = delete;
	gEGLDC &operator=(const gEGLDC &) = delete;

	// Creates an unpublished DC backed by an owned, zeroed 32-bit CPU surface.
	// The graphics accelerator must remain alive until the DC and pixmap die.
	// A false result leaves out unchanged; allocation failure terminates the process.
	static bool createSoftwareDC(const eSize &size, ePtr<gEGLDC> &out);

	// Creates an unpublished trial DC with readiness and fatal notifications.
	// The output must be empty and remains unchanged on failure. Initialize the
	// notifier's channel and stop signal first; they and the notifier must outlive
	// the DC and all callbacks. The accelerator lifetime rules above also apply.
	// This does not start EGL or establish display ownership.
	static bool createSupervisedSoftwareDC(const eSize &size, gEGLTrialNotifier &notifier,
		ePtr<gEGLDC> &out, bool scaleSoftwareResolution = false);

	// Direct mode reports rendering failures locally and has no readiness handshake.
	// The stop signal must outlive the DC and all of its callbacks.
	static bool createDirectSoftwareDC(const eSize &size, gEGLTrialStopSignal &stopSignal,
		ePtr<gEGLDC> &out, bool scaleSoftwareResolution = false);

	// Configure before startup; callbacks run synchronously and must not re-enter the DC.
	bool setReadinessObserver(std::function<void(bool)> observer);
	// Called on the render thread after readiness is revoked and before EGL
	// fallback cleanup. It must not re-enter the DC, block or throw.
	bool setPresentationFailureObserver(std::function<void()> observer);
	// Called once on the render thread after an unsupported resolution revokes
	// readiness and suspends drawing. It must not re-enter the DC, block or throw.
	bool setResolutionFailureObserver(std::function<void()> observer);
	// Opt in before startup. A failed EGL presentation permanently suspends this
	// DC without cleanup or fallback; the caller must stop it on the render thread.
	bool setSuspendOnPresentationFailure(bool enabled);
	// Opt in before startup. A failed GLES fill is logged and disables this
	// path; that command and subsequent drawing use the CPU surface.
	bool setExperimentalGPUFill(bool enabled);
	// Opt in before startup for eligible unscaled software pixmaps.
	bool setExperimentalTextureScene(bool enabled);
	// Select at most one experimental GLES alpha blending mode before startup.
	bool setExperimentalExactBlend(bool enabled);
	bool setExperimentalStandardBlend(bool enabled);
	// Opt in before startup to cross-fade the screen after a window is shown or
	// hidden. This blocks the render thread briefly; a failure disables the fade
	// and presents normally.
	bool setWindowFade(bool enabled);
	// Read only on the render thread.
	std::uint64_t windowFadeCount() const { return m_windowFadeCount; }
	std::uint64_t gpuFillCount() const { return m_gpuFillCount; }
	std::uint64_t textureBlitCount() const { return m_textureBlitCount; }
	// Synchronize before a render-thread callback accesses the CPU pixmap.
	bool syncForExternalAccess();
	// Render thread only. A pending paint must reach flush before another frame.
	unsigned long long selectionDeadline() const;
	void advanceSelectionMotion(unsigned long long nowUs);
	void setResolution(int width, int height, int bpp = 32) override;
	// Render thread only, after successful EGL startup and before exposing the
	// main DC to other threads. The caller must serialize backend selection.
	// The provider must outlive the main registration.
	bool registerAsMain();
	// Render thread only. Registration holds a reference until unregisterAsMain.
	bool isRegisteredMain() const { return m_mainRegistrationProvider != nullptr; }
	// Serialize selection before exposing any main DC; the caller must first
	// establish safe display ownership. Keep this DC, the controller, provider
	// and surface alive through registration or pending cleanup. Selected means
	// registered, not presented; a stopped failure does not confirm release.
	MainStartResult startAsMain(gRC &rc, INativeWindowProvider &provider);
	// Render thread only, after stop() succeeds. Stop submissions and serialize
	// all main-DC users first. The provider may be queried again on retry.
	bool unregisterAsMain();
	// Stop submissions and serialize all main-DC users before calling. The DC,
	// controller, provider and surface must remain alive until stopped. Pending
	// cleanup or unregistration must not trigger framebuffer use.
	MainStopResult stopAsMain(gRC &rc);
	// Provider, fallback captures and surface storage must remain valid until
	// stop succeeds and queued operations have drained, even if start fails.
	bool startWindow(INativeWindowProvider &provider,
		std::function<bool(const gUnmanagedSurface &)> fallback);
	// Render thread only. Software scaling is explicitly opt-in; otherwise a
	// changed mode, like any invalid mode, suspends the DC and revokes readiness.
	bool requestFixedResolution(int width, int height, int bpp);
	bool retryFallback();
	bool stop();
	// Render thread only. A true result confirms native display release and
	// blocks EGL restart, but does not acquire a framebuffer lock.
	bool stopForFramebuffer();
	// Call on the same thread, only after the external framebuffer user has
	// released its lock; permits a subsequent startWindow() and redraw.
	bool finishFramebufferHandover();
	// Render thread only, after readiness acknowledgement. Pass this trial's
	// channel and serialize its use with notifications and shutdown. The caller
	// must enforce an approval deadline and stop the trial on failure or timeout.
	TeletextApproval approveTeletextForTrial(gEGLTrialChannel &channel);
	// Render thread only. Visual suspension does not confirm display ownership.
	bool suspendForTeletext();
	// A failed restoration prevents restart; success still requires a full redraw.
	bool resumeAfterTeletext(bool framebufferRestored);
	bool lastPresentSucceeded() const { return m_presentationState.load() != PresentationState::unavailable; }
	bool usingFallback() const { return m_presentationState.load() == PresentationState::fallback; }
	// True only after a successful EGL presentation, not startup or fallback.
	bool isPresentingEGL() const { return m_presentationState.load() == PresentationState::egl; }
	// Render thread only; do not report an inactive or fallback presenter as GLES.
	bool getGraphicsInfo(gEGLGraphicsInfo &info) {
		return isPresentingEGL() && m_presenter.getGraphicsInfo(info);
	}
	int islocked() const override { return m_drawingGeneration.load() & 1; }
	std::uint64_t drawingGeneration() const { return m_drawingGeneration.load(); }
	void execPainter(const gOpcode *opcode, std::uint64_t generation);
	void discardUntracked(const gOpcode *opcode);
	void exec(const gOpcode *opcode) override;
};

void registerEGLDC(gEGLDC *dc);
void unregisterEGLDC(gEGLDC *dc);
// The caller must retain dc for the entire use of the returned pointer.
gEGLDC *findEGLDC(gDC *dc);
