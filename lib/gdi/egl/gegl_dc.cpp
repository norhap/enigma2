#include <lib/gdi/egl/gegl_dc.h>
#include <lib/gdi/egl/gegl_trial_channel.h>
#include <lib/gdi/egl/ganimationstyles.h>
#include <lib/gdi/accel.h>
#include <lib/base/eerror.h>
#include <lib/gdi/egl/gegl_traffic_stats.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

namespace
{
constexpr std::chrono::milliseconds windowFadeDuration(200);
// Beyond this, the CPU drawing of a pending batch is tracked by its bounding box.
constexpr size_t maxCpuDirtyRects = 32;
// Beyond this, the pixels a pending batch holds are tracked by their bounding box.
constexpr size_t maxSceneDirtyRects = 256;

bool changesOnlyState(const gOpcode &opcode)
{
	switch (opcode.opcode) {
	case gOpcode::setFont:
	case gOpcode::setBackgroundColor:
	case gOpcode::setForegroundColor:
	case gOpcode::setBackgroundColorRGB:
	case gOpcode::setForegroundColorRGB:
	case gOpcode::setGradient:
	case gOpcode::setRadius:
	case gOpcode::setBorder:
	case gOpcode::setOffset:
	case gOpcode::setClip:
	case gOpcode::addClip:
	case gOpcode::popClip:
		return true;
	default:
		return false;
	}
}

bool validSoftwareSize(int width, int height)
{
	return width > 0 && height > 0 && width <= std::numeric_limits<int>::max() / 4 &&
		height <= std::numeric_limits<int>::max() / (width * 4);
}

uint64_t regionPixels(const gRegion &region)
{
	uint64_t pixels = 0;
	for (const eRect &rect : region.rects)
		if (!rect.empty())
			pixels += static_cast<uint64_t>(rect.width()) * rect.height();
	return pixels;
}

// For the traffic report only. The opcode must have a bounded CPU draw area.
gEGLCpuDraw cpuDrawKind(const gOpcode &opcode, bool rounded)
{
	switch (opcode.opcode) {
	case gOpcode::fill:
	case gOpcode::fillRegion:
	case gOpcode::clear:
		return gEGLCpuDraw::fill;
	case gOpcode::rectangle:
		return gEGLCpuDraw::rectangle;
	case gOpcode::line:
		return gEGLCpuDraw::line;
	case gOpcode::blit:
	{
		const gOpcode::para::pblit &blit = *opcode.parm.blit;
		const gUnmanagedSurface &source = *blit.pixmap->surface;
		if (rounded)
			return gEGLCpuDraw::roundedBlit;
		if ((blit.flags & gPixmap::blitScale) &&
			(blit.position.width() != source.x || blit.position.height() != source.y))
			return gEGLCpuDraw::scaledBlit;
		if (source.transparent && (blit.flags & gPixmap::blitAlphaBlend) && !(blit.flags & gPixmap::blitAlphaTest))
			return gEGLCpuDraw::blendBlit;
		return gEGLCpuDraw::otherBlit;
	}
	default:
		return gEGLCpuDraw::text;
	}
}

bool disjointFromSurface(const void *data, uintptr_t bytes, const gUnmanagedSurface &target)
{
	const uintptr_t begin = reinterpret_cast<uintptr_t>(data);
	const uintptr_t targetBegin = reinterpret_cast<uintptr_t>(target.data);
	const uintptr_t targetBytes = static_cast<uintptr_t>(target.y) * target.stride;
	const uintptr_t limit = std::numeric_limits<uintptr_t>::max();
	return bytes <= limit - begin && targetBytes <= limit - targetBegin &&
		(begin + bytes <= targetBegin || targetBegin + targetBytes <= begin);
}

bool independentTextureSource(const gUnmanagedSurface &source, const gUnmanagedSurface &target)
{
	const int bypp = source.bpp == 32 ? 4 : source.bpp == 8 ? 1 : 0;
	if (!source.data || source.data_phys || !bypp || source.bypp != bypp ||
		source.x <= 0 || source.y <= 0 || source.stride <= 0 ||
		source.x > source.stride / bypp ||
		(bypp == 4 && (source.stride % 4 || reinterpret_cast<uintptr_t>(source.data) % alignof(uint32_t))) ||
		(source.bpp == 8 && source.clut.data && (source.clut.colors < 0 || source.clut.colors > 256)) ||
		source.y > std::numeric_limits<int>::max() / source.stride)
		return false;
	const uintptr_t sourceBytes = static_cast<uintptr_t>(source.y) * source.stride;
	if (!disjointFromSurface(source.data, sourceBytes, target))
		return false;
	return source.bpp != 8 || !source.clut.data || !source.clut.colors ||
		disjointFromSurface(source.clut.data, static_cast<uintptr_t>(source.clut.colors) * sizeof(gRGB), target);
}
}

gEGLDC::gEGLDC(gPixmap *pixmap) : gMainDC(pixmap, false)
{
	registerEGLDC(this);
}

gEGLDC::~gEGLDC()
{
	unregisterEGLDC(this);
	if (m_active)
		eWarning("[gEGLDC] destroyed without stopping on the render thread");
	if (m_framebufferHandover)
		eWarning("[gEGLDC] destroyed during a framebuffer handover");
}

bool gEGLDC::createSoftwareDC(const eSize &size, ePtr<gEGLDC> &out)
{
	const int width = size.width();
	const int height = size.height();
	if (!gAccel::getInstance()) {
		eWarning("[gEGLDC] software surface requires the graphics accelerator lifetime");
		return false;
	}
	if (!validSoftwareSize(width, height)) {
		eWarning("[gEGLDC] invalid software surface size %dx%d", width, height);
		return false;
	}
	ePtr<gPixmap> pixmap = new gPixmap(size, 32, gPixmap::accelNever);
	std::memset(pixmap->surface->data, 0, static_cast<size_t>(pixmap->surface->stride) * height);
	out = new gEGLDC(pixmap);
	return true;
}

bool gEGLDC::createSupervisedSoftwareDC(const eSize &size, gEGLTrialNotifier &notifier,
	ePtr<gEGLDC> &out, bool scaleSoftwareResolution)
{
	if (out) {
		eWarning("[gEGLDC] supervised software DC output must be empty");
		return false;
	}
	ePtr<gEGLDC> dc;
	if (!createSoftwareDC(size, dc))
		return false;
	if (!dc->setReadinessObserver([&notifier](bool ready) { notifier.notifyReadiness(ready); }) ||
		!dc->setPresentationFailureObserver([&notifier]() { notifier.notifyFatal(); }) ||
		!dc->setResolutionFailureObserver([&notifier]() { notifier.notifyFatal(); }) ||
		!dc->setSuspendOnPresentationFailure(true))
		return false;
	dc->m_scaleSoftwareResolution = scaleSoftwareResolution;
	out = dc;
	return true;
}

bool gEGLDC::createDirectSoftwareDC(const eSize &size, gEGLTrialStopSignal &stopSignal,
	ePtr<gEGLDC> &out, bool scaleSoftwareResolution)
{
	if (out || stopSignal.fd() < 0) {
		eWarning("[gEGLDC] direct software DC requires an empty output and a stop signal");
		return false;
	}
	ePtr<gEGLDC> dc;
	if (!createSoftwareDC(size, dc))
		return false;
	if (!dc->setPresentationFailureObserver([&stopSignal]() { stopSignal.requestOrExit(); }) ||
		!dc->setResolutionFailureObserver([&stopSignal]() { stopSignal.requestOrExit(); }) ||
		!dc->setSuspendOnPresentationFailure(true))
		return false;
	const char *gpuFill = std::getenv("E2EGL_GPU_FILL");
	if (gpuFill && std::strcmp(gpuFill, "1") == 0 && !dc->setExperimentalGPUFill(true))
		return false;
	const char *textureScene = std::getenv("E2EGL_TEXTURE_SCENE");
	if (textureScene && *textureScene) {
		if (std::strcmp(textureScene, "0") != 0 && std::strcmp(textureScene, "1") != 0) {
			eWarning("[gEGLDC] invalid E2EGL_TEXTURE_SCENE value");
			return false;
		}
		if (std::strcmp(textureScene, "1") == 0 && !dc->setExperimentalTextureScene(true))
			return false;
	}
	const char *exactBlend = std::getenv("E2EGL_EXACT_BLEND");
	if (exactBlend && *exactBlend) {
		if (std::strcmp(exactBlend, "0") != 0 && std::strcmp(exactBlend, "1") != 0) {
			eWarning("[gEGLDC] invalid E2EGL_EXACT_BLEND value");
			return false;
		}
		if (std::strcmp(exactBlend, "1") == 0 && !dc->setExperimentalExactBlend(true))
			return false;
	}
	const char *standardBlend = std::getenv("E2EGL_STANDARD_BLEND");
	if (standardBlend && *standardBlend) {
		if (std::strcmp(standardBlend, "0") != 0 && std::strcmp(standardBlend, "1") != 0) {
			eWarning("[gEGLDC] invalid E2EGL_STANDARD_BLEND value");
			return false;
		}
		if (std::strcmp(standardBlend, "1") == 0 && !dc->setExperimentalStandardBlend(true))
			return false;
	}
	const char *windowFade = std::getenv("E2EGL_WINDOW_FADE");
	const bool fadeConfigured = windowFade && *windowFade;
	if (fadeConfigured && std::strcmp(windowFade, "0") != 0 && std::strcmp(windowFade, "1") != 0) {
		eWarning("[gEGLDC] invalid E2EGL_WINDOW_FADE value");
		return false;
	}
	if (!dc->setWindowFade(!fadeConfigured || std::strcmp(windowFade, "1") == 0))
		return false;
	// Opt-in window effect, replacing the plain fade for window show and hide.
	const char *windowEffect = std::getenv("E2EGL_WINDOW_EFFECT");
	if (windowEffect && *windowEffect) {
		char *end = nullptr;
		const long preset = std::strtol(windowEffect, &end, 10);
		if (*end || preset < 0 || preset > 23 || windowAnimationIsStriped(static_cast<int>(preset))) {
			eWarning("[gEGLDC] invalid E2EGL_WINDOW_EFFECT value");
			return false;
		}
		dc->m_windowEffectPreset = static_cast<int>(preset);
	}
	dc->m_scaleSoftwareResolution = scaleSoftwareResolution;
	out = dc;
	return true;
}

bool gEGLDC::validSurface() const
{
	if (!m_pixmap || !m_pixmap->surface)
		return false;
	const gUnmanagedSurface &s = *m_pixmap->surface;
	return s.data && !s.data_phys && s.bpp == 32 && s.bypp == 4 &&
		s.x > 0 && s.y > 0 && s.stride > 0 && s.x <= s.stride / 4 &&
		s.stride % 4 == 0 && reinterpret_cast<uintptr_t>(s.data) % alignof(uint32_t) == 0 &&
		s.y <= std::numeric_limits<int>::max() / s.stride;
}

bool gEGLDC::matchesSurface() const
{
	return validSurface() && m_pixmap->surface == m_surface && m_surface->data == m_data &&
		m_surface->x == m_width && m_surface->y == m_height && m_surface->stride == m_stride;
}

bool gEGLDC::onOwnerThread(const char *operation) const
{
	if (m_owner == std::this_thread::get_id())
		return true;
	eWarning("[gEGLDC] %s called outside the owning render thread", operation);
	return false;
}

void gEGLDC::suspendDrawing()
{
	m_spinnerActive.store(false);
	if (!islocked())
		m_drawingGeneration.fetch_add(1);
}

void gEGLDC::resumeDrawing()
{
	if (islocked())
		m_drawingGeneration.fetch_add(1);
}

bool gEGLDC::setReadinessObserver(std::function<void(bool)> observer)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle) {
		eWarning("[gEGLDC] cannot change readiness observer while active");
		return false;
	}
	m_readinessObserver = std::move(observer);
	return true;
}

bool gEGLDC::setPresentationFailureObserver(std::function<void()> observer)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle) {
		eWarning("[gEGLDC] cannot change presentation failure observer while active");
		return false;
	}
	m_presentationFailureObserver = std::move(observer);
	return true;
}

bool gEGLDC::setResolutionFailureObserver(std::function<void()> observer)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle || m_resolutionRejected) {
		eWarning("[gEGLDC] cannot change resolution failure observer while active or rejected");
		return false;
	}
	m_resolutionFailureObserver = std::move(observer);
	return true;
}

bool gEGLDC::setSuspendOnPresentationFailure(bool enabled)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle || m_presentationFailureSuspended) {
		eWarning("[gEGLDC] cannot change presentation failure policy while active or suspended by failure");
		return false;
	}
	m_suspendOnPresentationFailure = enabled;
	return true;
}

bool gEGLDC::setExperimentalGPUFill(bool enabled)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle) {
		eWarning("[gEGLDC] cannot change GPU fill while active");
		return false;
	}
	m_gpuFillEnabled = enabled;
	return true;
}

bool gEGLDC::setExperimentalTextureScene(bool enabled)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle) {
		eWarning("[gEGLDC] cannot change texture scene while active");
		return false;
	}

	m_textureSceneEnabled = enabled;
	return true;
}

bool gEGLDC::setExperimentalExactBlend(bool enabled)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle ||
		(enabled && m_standardBlendEnabled)) {
		eWarning("[gEGLDC] cannot change exact blend while active or standard blend is enabled");
		return false;
	}
	m_exactBlendEnabled = enabled;
	return true;
}

bool gEGLDC::setExperimentalStandardBlend(bool enabled)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle ||
		(enabled && m_exactBlendEnabled)) {
		eWarning("[gEGLDC] cannot change standard blend while active or exact blend is enabled");
		return false;
	}
	m_standardBlendEnabled = enabled;
	return true;
}

bool gEGLDC::setWindowFade(bool enabled)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle) {
		eWarning("[gEGLDC] cannot change window fade while active");
		return false;
	}
	m_windowFadeEnabled = enabled;
	return true;
}

bool gEGLDC::cancelSelectionMotion()
{
	m_selectionPending = false;
	m_selectionSpec.releasePixmaps();
	if (!m_presenter.cancelSelectionMotion()) {
		eWarning("[gEGLDC] could not release selection animation captures");
		reportTextureFailure();
		return false;
	}
	return true;
}

// The bar is composed from the retained scene, so it needs a pending GPU batch that holds the
// frame before the move. The move itself is drawn by the batch that follows.
void gEGLDC::scheduleSelectionMotion(const gSelectionMotionSpec *spec)
{
	if (!spec || !gSelectionMotion::enabled() || m_windowFadePending || !m_surfacePresented ||
		!m_gpuDrewLast || m_presenter.usingFallback()) {
		cancelSelectionMotion();
		return;
	}
	gSelectionMotionSpec moved = *spec;
	moved.from.moveBy(m_current_offset);
	moved.to.moveBy(m_current_offset);
	moved.covered.moveBy(m_current_offset);
	moved.window.rect.moveBy(m_current_offset);
	const auto onScreen = [this](const eRect &rect) {
		return !rect.empty() && rect.left() >= 0 && rect.top() >= 0 &&
			rect.left() + rect.width() <= m_width && rect.top() + rect.height() <= m_height;
	};
	if (!onScreen(moved.from) || !onScreen(moved.to)) {
		cancelSelectionMotion();
		return;
	}
	if ((m_selectionPending || !m_presenter.canRetargetSelection(moved)) && !cancelSelectionMotion())
		return;
	if (!m_presenter.captureSelectionBefore()) {
		cancelSelectionMotion();
		return;
	}
	m_selectionSpec = moved;
	m_selectionPending = true;
}

void gEGLDC::scheduleWindowFade(bool showing, const eRect &rect)
{
	if (!cancelSelectionMotion())
		return;
	if (!m_windowFadeEnabled || m_windowFadePending || !m_surfacePresented || m_presenter.usingFallback())
		return;
	// The window effect stays on the GPU: the scene before the change is kept now and the
	// scene after it is copied at the flush, so the readback is skipped.
	// It starts only when the GPU drew last, as it did when CPU drawing ended the batch.
	if (m_windowEffectPreset >= 0 && m_gpuDrewLast && !rect.empty() && rect.left() >= 0 &&
		rect.top() >= 0 && rect.left() + rect.width() <= m_width && rect.top() + rect.height() <= m_height &&
		m_presenter.captureWindowBefore()) {
		m_windowEffectPending = m_windowFadePending = true;
		m_windowEffectShowing = showing;
		m_windowEffectRect = rect;
		return;
	}
	// While a GPU batch is pending, the retained scene already holds the current frame.
	// Copying it avoids reading the whole screen back to the CPU before the fade.
	if (m_textureBatchPending && m_presenter.captureSceneFrame(*m_surface)) {
		m_windowFadePending = true;
		return;
	}
	// The fade snapshot is taken from the CPU surface, so pending GPU blits must be read back first.
	if (!syncTextureBatch())
		return;
	if (m_presenter.captureFrame(*m_surface))
		m_windowFadePending = true;
	else
		disableWindowFade();
}

bool gEGLDC::presentWindowFade()
{
	if (!m_windowFadePending)
		return false;
	m_windowFadePending = false;
	if (std::exchange(m_windowEffectPending, false))
		return presentWindowEffect();
	if (m_presenter.usingFallback())
		return false;
	// While a batch is pending the scene holds the new frame, so the fade needs no CPU pixels.
	const bool faded = m_textureBatchPending ? m_presenter.presentSceneFade(windowFadeDuration) :
		m_presenter.presentFade(*m_surface, windowFadeDuration);
	if (!faded) {
		disableWindowFade();
		return false;
	}
	if (++m_windowFadeCount == 1)
		eWarning("[gEGLDC] GLES window fade active");
	return true;
}

bool gEGLDC::presentWindowEffect()
{
	// The captured scene before the change is only used when the GPU drew the frame's last pixels.
	if (m_presenter.usingFallback() || !m_gpuDrewLast) {
		m_presenter.discardWindowBefore();
		return false;
	}
	if (!m_presenter.presentWindowEffect(m_windowEffectRect, m_windowEffectShowing, m_windowEffectPreset,
		windowFadeDuration)) {
		m_windowEffectPreset = -1;
		eWarning("[gEGLDC] GLES window effect failed; continuing without it");
		return false;
	}
	return true;
}

void gEGLDC::disableWindowFade()
{
	m_windowFadeEnabled = false;
	eWarning("[gEGLDC] window fade failed; continuing without it");
}

void gEGLDC::reportTextureFailure()
{
	if (m_presentationFailureSuspended)
		return;
	eWarning("[gEGLDC] retained texture scene failed; drawing suspended");
	m_presentationState.store(PresentationState::unavailable);
	m_presentationFailureSuspended = true;
	reportReadiness(false);
	suspendDrawing();
	if (m_presentationFailureObserver)
		m_presentationFailureObserver();
}

bool gEGLDC::syncTextureBatch()
{
	m_gpuDrewLast = false;
	if (!m_textureBatchPending)
		return true;
	if (!matchesSurface() || !m_presenter.readScene(*m_surface, m_textureDirty)) {
		reportTextureFailure();
		return false;
	}
	if (eglTrafficStatsEnabled())
		recordEGLCpuDraw(gEGLCpuDraw::fullSync, regionPixels(m_textureDirty));
	// The CPU surface is complete again, so the scene and what was not uploaded to it are dropped.
	m_textureDirty = gRegion();
	m_cpuDirty = gRegion();
	m_cpuDrawReady = m_sceneDrawReady = false;
	m_textureBatchPending = false;
	return true;
}

gEGLDC::CpuDraw gEGLDC::cpuDrawArea(const gOpcode &opcode, gRegion &area, bool &overwrite) const
{
	overwrite = false;
	switch (opcode.opcode) {
	case gOpcode::fill:
	{
		eRect rect = opcode.parm.fill->area;
		rect.moveBy(m_current_offset);
		area = m_current_clip & rect;
		overwrite = true;
		return CpuDraw::bounded;
	}
	case gOpcode::fillRegion:
	{
		gRegion region = opcode.parm.fillRegion->region;
		region.moveBy(m_current_offset);
		area = m_current_clip & region;
		overwrite = true;
		return CpuDraw::bounded;
	}
	case gOpcode::clear:
		area = m_current_clip;
		overwrite = true;
		return CpuDraw::bounded;
	case gOpcode::rectangle:
	{
		eRect rect = opcode.parm.rectangle->area;
		rect.moveBy(m_current_offset);
		area = m_current_clip & rect;
		return CpuDraw::bounded;
	}
	case gOpcode::blit:
	{
		const gPixmap *pixmap = opcode.parm.blit->pixmap;
		const gUnmanagedSurface *source = pixmap ? pixmap->surface : nullptr;
		// A source or palette inside the target would be read outside the clip.
		if (!source || !source->data || source->y <= 0 || source->stride <= 0 ||
			source->y > std::numeric_limits<int>::max() / source->stride ||
			!disjointFromSurface(source->data, static_cast<uintptr_t>(source->y) * source->stride, *m_surface) ||
			(source->clut.data && source->clut.colors > 0 &&
			 !disjointFromSurface(source->clut.data, static_cast<uintptr_t>(source->clut.colors) * sizeof(gRGB), *m_surface)))
			return CpuDraw::unknown;
		area = m_current_clip;
		if (opcode.parm.blit->clip.valid()) {
			eRect clip = opcode.parm.blit->clip;
			clip.moveBy(m_current_offset);
			area &= clip;
		}
		return CpuDraw::bounded;
	}
	case gOpcode::line:
	case gOpcode::renderText:
	case gOpcode::renderPara:
		area = m_current_clip;
		return CpuDraw::bounded;
	case gOpcode::flush:
	case gOpcode::waitVSync:
	case gOpcode::flip:
		return CpuDraw::none;
	default:
		return changesOnlyState(opcode) ? CpuDraw::none : CpuDraw::unknown;
	}
}

bool gEGLDC::prepareCpuOpcode(const gOpcode &opcode)
{
	gRegion area;
	bool overwrite = false;
	if (cpuDrawArea(opcode, area, overwrite) != CpuDraw::bounded)
		return syncTextureBatch();
	m_gpuDrewLast = false;
	return prepareCpuDraw(area, overwrite, cpuDrawKind(opcode, m_radius != 0));
}

// Pixels the scene holds and the CPU surface does not are read back only inside area, and not
// at all when the CPU replaces them. The area is uploaded again before the scene is next used.
bool gEGLDC::prepareCpuDraw(const gRegion &area, bool overwrite, gEGLCpuDraw kind)
{
	if (!m_textureBatchPending || area.rects.empty())
		return true;
	if (m_cpuDrawReady && area == m_cpuDrawArea)
		return true;
	if (eglTrafficStatsEnabled())
		recordEGLCpuDraw(kind, regionPixels(area));
	gRegion dirty = m_cpuDirty | area;
	const bool collapsed = dirty.rects.size() > maxCpuDirtyRects;
	if (collapsed)
		dirty = gRegion(dirty.extends);
	// A collapsed region also covers pixels this draw does not replace.
	const gRegion &claimed = collapsed ? dirty : area;
	if (!overwrite || collapsed) {
		const gRegion stale = m_textureDirty & claimed;
		if (!stale.rects.empty() && (!matchesSurface() || !m_presenter.readScene(*m_surface, stale))) {
			reportTextureFailure();
			return false;
		}
	}
	m_textureDirty -= claimed;
	m_sceneDrawReady = false;
	m_cpuDirty = dirty;
	m_cpuDrawArea = area;
	m_cpuDrawReady = true;
	return true;
}

bool gEGLDC::uploadCpuDirty()
{
	if (m_cpuDirty.rects.empty())
		return true;
	if (!matchesSurface() || !m_presenter.updateScene(*m_surface, m_cpuDirty))
		return false;
	m_cpuDirty = gRegion();
	m_cpuDrawReady = false;
	return true;
}

bool gEGLDC::prepareScene(bool fullOverwrite)
{
	return m_textureBatchPending ? uploadCpuDirty() : m_presenter.resetScene(*m_surface, fullOverwrite);
}

void gEGLDC::markSceneDrawn(const gRegion &clip)
{
	// The glyphs of one text all draw inside the same clip.
	if (!m_sceneDrawReady || clip != m_sceneDrawArea) {
		m_textureDirty |= clip;
		// The scene is complete here, so claiming more of it is safe; it only reads back more later.
		if (m_textureDirty.rects.size() > maxSceneDirtyRects)
			m_textureDirty = gRegion(m_textureDirty.extends);
		m_sceneDrawArea = clip;
		m_sceneDrawReady = true;
	}
	m_textureBatchPending = m_gpuDrewLast = true;
	m_cpuDrawReady = false;
}

void gEGLDC::fillTextBackground(const gRegion &clip)
{
	// A text opcode skips the readback while its glyphs can go to the GPU, but the CPU draws this fill.
	if (prepareCpuDraw(clip, true, gEGLCpuDraw::text))
		gDC::fillTextBackground(clip);
}

bool gEGLDC::syncForExternalAccess()
{
	if (m_selectionPending) {
		if (!cancelSelectionMotion())
			return false;
	}
	else if (m_presenter.selectionActive() && !m_presenter.finishSelectionMotion()) {
		eWarning("[gEGLDC] selection animation could not present its final frame");
		if (!cancelSelectionMotion())
			return false;
		const bool success = presentNormal(m_textureBatchPending);
		updatePresentationState(success);
		if (!success)
			return false;
	}
	m_surfacePresented = false;
	if (!m_textureBatchPending)
		return true;
	if (!onOwnerThread("syncForExternalAccess"))
		return false;
	return syncTextureBatch();
}

unsigned long long gEGLDC::selectionDeadline() const
{
	return !islocked() && !m_selectionPending ? m_presenter.selectionDeadline() : 0;
}

void gEGLDC::advanceSelectionMotion(unsigned long long nowUs)
{
	if (!selectionDeadline())
		return;
	if (!onOwnerThread("advanceSelectionMotion") || !matchesSurface()) {
		eWarning("[gEGLDC] cannot advance selection on this surface or thread");
		cancelSelectionMotion();
		reportTextureFailure();
		return;
	}
	if (gSelectionMotion::enabled() ? m_presenter.advanceSelectionMotion(nowUs) : m_presenter.finishSelectionMotion())
		return;
	eWarning("[gEGLDC] selection animation failed; presenting the completed scene");
	if (!cancelSelectionMotion())
		return;
	const bool success = presentNormal(m_textureBatchPending);
	updatePresentationState(success);
}

bool gEGLDC::presentNormal(bool retainedScene)
{
	m_presentationState.store(PresentationState::unavailable);
	// The scene is presented as the frame, so it must hold what the CPU drew.
	if (retainedScene && !uploadCpuDirty()) {
		reportTextureFailure();
		return false;
	}
	const auto onFailure = [this]() {
		// The fallback presenter draws the CPU surface after this callback.
		if (!syncTextureBatch())
			return false;
		reportReadiness(false);
		if (m_suspendOnPresentationFailure)
			m_presentationFailureSuspended = true;
		if (m_presentationFailureObserver)
			m_presentationFailureObserver();
		return true;
	};
	return retainedScene ?
		m_presenter.presentScene(*m_surface, onFailure, !m_suspendOnPresentationFailure) :
		m_presenter.present(*m_surface, onFailure, !m_suspendOnPresentationFailure);
}

void gEGLDC::updatePresentationState(bool success)
{
	m_surfacePresented = success;
	m_presentationState.store(!success ? PresentationState::unavailable :
		m_presenter.usingFallback() ? PresentationState::fallback : PresentationState::egl);
	reportReadiness(success && !m_presenter.usingFallback());
	if (!success) {
		eWarning("[gEGLDC] presentation failed; drawing suspended pending retry");
		suspendDrawing();
	}
}

bool gEGLDC::supportsListboxAnimations() const
{
	return true;
}

bool gEGLDC::hasGlyphLut() const
{
	return m_textureSceneEnabled && m_mainRegistrationProvider && !m_presenter.usingFallback() &&
		m_glyphLutEnabled && m_surface && m_surface->bpp == 32;
}

bool gEGLDC::renderGlyphLut(const ePoint &pos, gPixmap *glyph_mask, const gRegion *textClip, const uint32_t *lut, bool blend)
{
	if (!blend && hasGlyphLut() && glyph_mask && glyph_mask->surface && textClip && lut) {
		const bool hadPending = m_textureBatchPending;
		if (!prepareScene(false)) {
			if (hadPending) {
				reportTextureFailure();
			} else {
				m_textureSceneEnabled = false;
				eWarning("[gEGLDC] texture scene unavailable; text continues on the CPU");
			}
			return false;
		}
		if (m_presenter.drawGlyph(*glyph_mask->surface, pos.x(), pos.y(), lut, *textClip)) {
			markSceneDrawn(*textClip);
			return true;
		}
		m_glyphLutEnabled = false;
		eWarning("[gEGLDC] GLES glyph drawing failed; text continues on the CPU");
	}
	// The CPU draws this glyph. It reads and writes the surface only inside the text clip.
	m_gpuDrewLast = false;
	if (textClip)
		prepareCpuDraw(*textClip, false, gEGLCpuDraw::text);
	else
		syncTextureBatch();
	return false;
}

void gEGLDC::setResolution(int width, int height, int bpp)
{
	gRC *rc = gRC::getInstance();
	if (!rc) {
		eWarning("[gEGLDC] cannot request resolution without a render thread");
		return;
	}
	rc->invoke([this, width, height, bpp]() {
		requestFixedResolution(width, height, bpp);
	});
}

bool gEGLDC::registerAsMain()
{
	if (!m_active || !onOwnerThread("registerAsMain") || islocked() ||
		!matchesSurface() || m_presenter.usingFallback()) {
		eWarning("[gEGLDC] cannot register an inactive or unavailable EGL main DC");
		return false;
	}
	if (!tryRegisterInstance()) {
		eWarning("[gEGLDC] a main DC is already registered");
		return false;
	}
	AddRef();
	m_mainRegistrationOwner = std::this_thread::get_id();
	m_mainRegistrationProvider = m_provider;
	return true;
}

gEGLDC::MainStartResult gEGLDC::startAsMain(gRC &rc, INativeWindowProvider &provider)
{
	if (gRC::getInstance() != &rc) {
		eWarning("[gEGLDC] main startup requires the active render controller");
		return MainStartResult::invalidState;
	}
	MainStartResult result = MainStartResult::invalidState;
	rc.invoke([&]() {
		ePtr<gMainDC> current;
		if (gMainDC::getInstance(current) == 0) {
			result = MainStartResult::mainPresent;
			return;
		}
		if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle || m_mainRegistrationProvider) {
			eWarning("[gEGLDC] main startup requires an idle DC");
			return;
		}
		const bool started = startWindow(provider, [](const gUnmanagedSurface &) { return false; });
		if (started && !usingFallback() && registerAsMain())
			result = MainStartResult::selected;
		else
			result = stop() ? MainStartResult::failedStopped : MainStartResult::cleanupPending;
	});
	return result;
}

bool gEGLDC::unregisterAsMain()
{
	if (m_mainRegistrationOwner != std::this_thread::get_id() ||
		m_active || m_framebufferHandover || m_teletextState == TeletextState::suspended || !m_mainRegistrationProvider ||
		!m_mainRegistrationProvider->allowsFramebufferFallback()) {
		eWarning("[gEGLDC] cannot unregister the main DC before confirmed release on the render thread");
		return false;
	}
	ePtr<gEGLDC> keepAlive(this);
	if (!unregisterInstance()) {
		eWarning("[gEGLDC] this DC is not the registered main DC");
		return false;
	}
	m_mainRegistrationOwner = std::thread::id();
	m_mainRegistrationProvider = nullptr;
	m_teletextTrialApproved = false;
	Release();
	return true;
}

gEGLDC::MainStopResult gEGLDC::stopAsMain(gRC &rc)
{
	if (gRC::getInstance() != &rc) {
		eWarning("[gEGLDC] main shutdown requires the active render controller");
		return MainStopResult::invalidState;
	}
	ePtr<gEGLDC> keepAlive(this);
	MainStopResult result = MainStopResult::invalidState;
	rc.invoke([&]() {
		ePtr<gMainDC> current;
		if (gMainDC::getInstance(current) != 0 || current.operator->() != this ||
			m_mainRegistrationOwner != std::this_thread::get_id() ||
			!m_mainRegistrationProvider || m_framebufferHandover ||
			m_teletextState == TeletextState::suspended) {
			eWarning("[gEGLDC] main shutdown requires this registered DC");
			return;
		}
		if (!stop())
			result = MainStopResult::cleanupPending;
		else if (!unregisterAsMain())
			result = MainStopResult::unregisterPending;
		else
			result = MainStopResult::stopped;
	});
	return result;
}

void gEGLDC::reportReadiness(bool ready)
{
	if (m_readinessReported == ready)
		return;
	m_readinessReported = ready;
	if (m_readinessObserver)
		m_readinessObserver(ready);
}

bool gEGLDC::startWindow(INativeWindowProvider &provider,
	std::function<bool(const gUnmanagedSurface &)> fallback)
{
	if (m_active || m_framebufferHandover || m_teletextState != TeletextState::idle ||
		m_resolutionRejected || m_presentationFailureSuspended || !validSurface() || !fallback) {
		eWarning("[gEGLDC] active, handed over, suspended by failure, resolution rejected, or invalid surface or fallback");
		return false;
	}
	if (m_mainRegistrationProvider &&
		(m_mainRegistrationProvider != &provider || m_mainRegistrationOwner != std::this_thread::get_id())) {
		eWarning("[gEGLDC] registered main DC requires its original provider and render thread");
		return false;
	}
	if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
		eWarning("[gEGLDC] cannot start while another context is current");
		return false;
	}
	m_owner = std::this_thread::get_id();
	m_provider = &provider;
	m_surface = m_pixmap->surface;
	m_data = m_surface->data;
	m_width = m_surface->x;
	m_height = m_surface->y;
	m_stride = m_surface->stride;
	m_active = true;
	m_presentationState.store(PresentationState::unavailable);
	const bool started = m_presenter.startWindow(provider, m_width, m_height, *m_surface, std::move(fallback));
	if (started && m_presenter.usingFallback())
		m_presentationState.store(PresentationState::fallback);
	if (started)
		resumeDrawing();
	return started;
}

bool gEGLDC::requestFixedResolution(int width, int height, int bpp)
{
	if (!m_active || !onOwnerThread("requestFixedResolution") || m_resolutionRejected) {
		eWarning("[gEGLDC] cannot request resolution without an active, usable DC");
		return false;
	}
	if (!syncTextureBatch())
		return false;
	if (width == m_width && height == m_height && bpp == 32 && matchesSurface())
		return true;
	if (m_scaleSoftwareResolution && bpp == 32 && validSoftwareSize(width, height) &&
		!islocked() && !m_presenter.usingFallback() && matchesSurface()) {
		ePtr<gPixmap> next = new gPixmap(eSize(width, height), 32, gPixmap::accelNever);
		std::memset(next->surface->data, 0, static_cast<size_t>(next->surface->stride) * height);
		suspendDrawing();
		m_windowFadePending = m_windowEffectPending = m_surfacePresented = false;
		if (!cancelSelectionMotion())
			return false;
		m_presenter.discardWindowBefore();
		if (!m_presenter.discardFrames())
			disableWindowFade();
		bool failureReported = false;
		const bool presented = m_presenter.present(*next->surface, [this, &failureReported]() {
			failureReported = true;
			m_presentationState.store(PresentationState::unavailable);
			reportReadiness(false);
			m_presentationFailureSuspended = true;
			if (m_presentationFailureObserver)
				m_presentationFailureObserver();
			return true;
		}, false);
		if (presented && !m_presenter.usingFallback()) {
			m_pixmap = next;
			m_surface = next->surface;
			m_data = m_surface->data;
			m_width = width;
			m_height = height;
			m_stride = m_surface->stride;
			m_current_offset = ePoint(0, 0);
			m_current_clip = gRegion();
			while (!m_clip_stack.empty())
				m_clip_stack.pop();
			m_presentationState.store(PresentationState::egl);
			resumeDrawing();
			reportReadiness(true);
			eWarning("[gEGLDC] software resolution %dx%d scaled to the original EGL window", width, height);
			return true;
		}
		m_presentationState.store(PresentationState::unavailable);
		m_resolutionRejected = true;
		if (!failureReported) {
			reportReadiness(false);
			m_presentationFailureSuspended = true;
			if (m_presentationFailureObserver)
				m_presentationFailureObserver();
		}
		eWarning("[gEGLDC] failed to present resized software surface %dx%d", width, height);
		return false;
	}
	m_resolutionRejected = true;
	m_presentationState.store(PresentationState::unavailable);
	reportReadiness(false);
	suspendDrawing();
	eWarning("[gEGLDC] resolution %dx%dx%d requires stopping the EGL trial", width, height, bpp);
	if (m_resolutionFailureObserver)
		m_resolutionFailureObserver();
	return false;
}

bool gEGLDC::retryFallback()
{
	if (!m_active || m_resolutionRejected || m_presentationFailureSuspended || !onOwnerThread("retryFallback") || !islocked() || !matchesSurface()) {
		eWarning("[gEGLDC] cannot retry fallback without a suspended DC and the original surface");
		return false;
	}
	if (!m_presenter.retryFallback(*m_surface))
		return false;
	m_presentationState.store(PresentationState::fallback);
	resumeDrawing();
	return true;
}

bool gEGLDC::stop()
{
	if (!m_active)
		return true;
	if (!onOwnerThread("stop"))
		return false;
	if (!syncTextureBatch())
		return false;
	m_windowFadePending = m_windowEffectPending = m_surfacePresented = m_spinnerFlush = false;
	cancelSelectionMotion();
	m_presentationState.store(PresentationState::unavailable);
	reportReadiness(false);
	suspendDrawing();
	if (!m_presenter.stop())
		return false;
	m_active = false;
	m_owner = std::thread::id();
	m_provider = nullptr;
	m_surface = nullptr;
	m_data = nullptr;
	m_width = m_height = m_stride = 0;
	return true;
}

bool gEGLDC::stopForFramebuffer()
{
	if (!m_active || m_teletextState != TeletextState::idle || !onOwnerThread("stopForFramebuffer"))
		return false;
	INativeWindowProvider *provider = m_provider;
	const std::thread::id owner = m_owner;
	if (!stop())
		return false;
	if (!provider || !provider->allowsFramebufferFallback()) {
		eWarning("[gEGLDC] native provider has not released display ownership");
		return false;
	}
	m_framebufferHandover = true;
	m_handoverOwner = owner;
	return true;
}

bool gEGLDC::finishFramebufferHandover()
{
	if (!m_framebufferHandover || m_handoverOwner != std::this_thread::get_id()) {
		eWarning("[gEGLDC] no framebuffer handover on the owning render thread");
		return false;
	}
	m_framebufferHandover = false;
	m_handoverOwner = std::thread::id();
	return true;
}

gEGLDC::TeletextApproval gEGLDC::approveTeletextForTrial(gEGLTrialChannel &channel)
{
	if (!m_active || !onOwnerThread("approveTeletextForTrial") ||
		!m_mainRegistrationProvider || m_teletextState != TeletextState::idle ||
		!m_readinessObserver || !m_readinessReported || !isPresentingEGL() || !m_suspendOnPresentationFailure ||
		!m_presentationFailureObserver) {
		eWarning("[gEGLDC] supervised teletext approval requires a presenting trial");
		return TeletextApproval::failed;
	}
	const auto approval = channel.checkApproval();
	if (approval == gEGLTrialChannel::Approval::pending)
		return TeletextApproval::pending;
	if (approval == gEGLTrialChannel::Approval::failed) {
		m_presentationFailureObserver();
		return TeletextApproval::failed;
	}
	m_teletextTrialApproved = true;
	return TeletextApproval::approved;
}

bool gEGLDC::suspendForTeletext()
{
	if (!m_active || !onOwnerThread("suspendForTeletext") ||
		m_teletextState != TeletextState::idle || !m_mainRegistrationProvider ||
		m_mainRegistrationProvider != m_provider || m_presenter.usingFallback() ||
		(m_readinessObserver && !m_teletextTrialApproved) || islocked() || !matchesSurface()) {
		eWarning("[gEGLDC] cannot suspend the main graphics for teletext");
		return false;
	}
	if (!stop()) {
		m_teletextState = TeletextState::failed;
		eWarning("[gEGLDC] teletext suspension failed");
		if (m_presentationFailureObserver && (m_teletextTrialApproved || !m_readinessObserver))
			m_presentationFailureObserver();
		return false;
	}
	m_teletextState = TeletextState::suspended;
	return true;
}

bool gEGLDC::resumeAfterTeletext(bool framebufferRestored)
{
	if (m_mainRegistrationOwner != std::this_thread::get_id() ||
		m_teletextState != TeletextState::suspended || !m_mainRegistrationProvider) {
		eWarning("[gEGLDC] no teletext suspension on the owning render thread");
		return false;
	}
	if (!framebufferRestored) {
		m_teletextState = TeletextState::failed;
		eWarning("[gEGLDC] framebuffer access or restoration is uncertain; EGL remains stopped");
		if (m_presentationFailureObserver && (m_teletextTrialApproved || !m_readinessObserver))
			m_presentationFailureObserver();
		return false;
	}
	INativeWindowProvider *provider = m_mainRegistrationProvider;
	m_teletextState = TeletextState::idle;
	if (!startWindow(*provider, [](const gUnmanagedSurface &) { return false; }) ||
		usingFallback()) {
		m_teletextState = TeletextState::failed;
		eWarning("[gEGLDC] graphics restart after teletext failed");
		if (m_presentationFailureObserver && (m_teletextTrialApproved || !m_readinessObserver))
			m_presentationFailureObserver();
		return false;
	}
	return true;
}

void gEGLDC::execPainter(const gOpcode *opcode, std::uint64_t generation)
{
	if (generation != drawingGeneration() || islocked()) {
		discardOpcode(opcode);
		return;
	}
	exec(opcode);
}

void gEGLDC::discardUntracked(const gOpcode *opcode)
{
	eWarning("[gEGLDC] rejecting an untracked queued drawing command");
	discardOpcode(opcode);
}

void gEGLDC::exec(const gOpcode *opcode)
{
	if (islocked()) {
		discardOpcode(opcode);
		return;
	}
	if (!onOwnerThread("exec") || !matchesSurface()) {
		eWarning("[gEGLDC] surface changed or drawing used the wrong thread; suspending");
		m_presentationState.store(PresentationState::unavailable);
		reportReadiness(false);
		suspendDrawing();
		discardOpcode(opcode);
		return;
	}
	switch (opcode->opcode) {
	case gOpcode::sendShow:
	case gOpcode::sendHide:
	case gOpcode::sendListboxSelection:
		// These keep a copy of the scene, which must hold what the CPU drew as well.
		if (m_textureBatchPending && !uploadCpuDirty()) {
			reportTextureFailure();
			discardOpcode(opcode);
			return;
		}
		if (opcode->opcode == gOpcode::sendListboxSelection)
			scheduleSelectionMotion(opcode->parm.setListboxSelection);
		else
			scheduleWindowFade(opcode->opcode == gOpcode::sendShow,
				eRect(opcode->parm.setShowHideInfo->point, opcode->parm.setShowHideInfo->size));
		discardOpcode(opcode);
		return;
#ifdef USE_LIBVUGLES2
	case gOpcode::sendShowItem:
	case gOpcode::setFlush:
	case gOpcode::setView:
		discardOpcode(opcode);
		return;
#endif
	default:
		break;
	}
	// The desktop can clear an empty background region before painting a list.
	// This changes no pixels and must not interrupt a running selection.
	if (opcode->opcode == gOpcode::clear && m_current_clip.empty()) {
		discardOpcode(opcode);
		return;
	}
	if (!m_selectionPending && m_presenter.selectionActive() &&
		(opcode->opcode == gOpcode::flush || !changesOnlyState(*opcode)) && !cancelSelectionMotion()) {
		discardOpcode(opcode);
		return;
	}
	if (opcode->opcode != gOpcode::flush && !changesOnlyState(*opcode))
		m_surfacePresented = false;
	// A blended blit only joins a pending batch. Starting one would upload the
	// whole surface and read it back for work the CPU path can do in place.
	if (m_textureSceneEnabled && m_mainRegistrationProvider && !m_presenter.usingFallback() &&
		opcode->opcode == gOpcode::blit &&
		!m_radius &&
		opcode->parm.blit->pixmap && opcode->parm.blit->pixmap->surface &&
		!(opcode->parm.blit->flags & ~(gPixmap::blitAlphaTest | gPixmap::blitAlphaBlend |
			gPixmap::blitScale | gPixmap::blitKeepAspectRatio | gPixmap::blitHAlignCenter |
			gPixmap::blitHAlignRight | gPixmap::blitVAlignCenter | gPixmap::blitVAlignBottom)) &&
		(!(opcode->parm.blit->flags & gPixmap::blitAlphaBlend) ||
		 (opcode->parm.blit->flags & gPixmap::blitAlphaTest) ||
		 !opcode->parm.blit->pixmap->surface->transparent ||
		 (m_textureBatchPending && (m_standardBlendEnabled ||
		  (m_exactBlendEnabled &&
		   (opcode->parm.blit->pixmap->surface->bpp == 32 || opcode->parm.blit->pixmap->surface->bpp == 8) &&
		   m_presenter.supportsExactBlend())))) &&
		independentTextureSource(*opcode->parm.blit->pixmap->surface, *m_surface)) {
		const gUnmanagedSurface &source = *opcode->parm.blit->pixmap->surface;
		const eRect &position = opcode->parm.blit->position;
		const int flags = opcode->parm.blit->flags;
		const int64_t width = static_cast<int64_t>(position.right()) - position.left();
		const int64_t height = static_cast<int64_t>(position.bottom()) - position.top();
		const int64_t left = static_cast<int64_t>(position.left()) + m_current_offset.x();
		const int64_t top = static_cast<int64_t>(position.top()) + m_current_offset.y();
		int64_t x = left;
		int64_t y = top;
		const int64_t min = std::numeric_limits<int>::min();
		const int64_t max = std::numeric_limits<int>::max();
		const int64_t right = static_cast<int64_t>(position.right()) + m_current_offset.x();
		const int64_t bottom = static_cast<int64_t>(position.bottom()) + m_current_offset.y();
		if (!(flags & gPixmap::blitScale) && width >= 0 && height >= 0 && width <= max && height <= max) {
			if (flags & gPixmap::blitHAlignCenter)
				x += (width - source.x) / 2;
			else if (flags & gPixmap::blitHAlignRight)
				x += width - source.x;
			if (flags & gPixmap::blitVAlignCenter)
				y += (height - source.y) / 2;
			else if (flags & gPixmap::blitVAlignBottom)
				y += height - source.y;
		}
		const eRect &blitClip = opcode->parm.blit->clip;
		const int64_t clipLeft = static_cast<int64_t>(blitClip.left()) + m_current_offset.x();
		const int64_t clipTop = static_cast<int64_t>(blitClip.top()) + m_current_offset.y();
		const int64_t clipRight = static_cast<int64_t>(blitClip.right()) + m_current_offset.x();
		const int64_t clipBottom = static_cast<int64_t>(blitClip.bottom()) + m_current_offset.y();
		if (width >= min && width <= max && height >= min && height <= max &&
			left >= min && left <= max && top >= min && top <= max &&
			right >= min && right <= max && bottom >= min && bottom <= max &&
			(!(flags & gPixmap::blitScale) || (width == source.x && height == source.y)) &&
			x >= min && y >= min && x + source.x <= max && y + source.y <= max &&
			(!blitClip.valid() || (clipLeft >= min && clipTop >= min &&
				clipRight <= max && clipBottom <= max))) {
			gRegion clip = m_current_clip & eRect(static_cast<int>(x), static_cast<int>(y), source.x, source.y);
			if (blitClip.valid())
				clip &= eRect(ePoint(static_cast<int>(clipLeft), static_cast<int>(clipTop)),
					ePoint(static_cast<int>(clipRight), static_cast<int>(clipBottom)));
			if (clip.rects.empty()) {
				m_radius_edges = 0;
				discardOpcode(opcode);
				return;
			}
			const bool hadPending = m_textureBatchPending;
			const bool alphaTest = source.transparent && (opcode->parm.blit->flags & gPixmap::blitAlphaTest);
			const bool alphaBlend = source.transparent && !alphaTest &&
				(opcode->parm.blit->flags & gPixmap::blitAlphaBlend);
			const gEGLBlendMode blend = !alphaBlend ? gEGLBlendMode::none :
				m_standardBlendEnabled ? gEGLBlendMode::standard : gEGLBlendMode::exact;
			const bool fullOverwrite = !alphaTest && !alphaBlend && clip.rects.size() == 1 &&
				clip.rects.front() == eRect(0, 0, m_width, m_height);
			if (prepareScene(fullOverwrite) &&
				m_presenter.blitScene(source, static_cast<int>(x), static_cast<int>(y), clip, alphaTest, blend)) {
				markSceneDrawn(clip);
				m_radius_edges = 0;
				++m_textureBlitCount;
				if (m_textureBlitCount == 1)
					eWarning("[gEGLDC] experimental retained GLES texture blits active");
				if (blend == gEGLBlendMode::exact && !m_exactBlendReported) {
					m_exactBlendReported = true;
					eWarning("[gEGLDC] experimental GLES exact alpha blending active");
				}
				discardOpcode(opcode);
				return;
			}
			if (hadPending) {
				reportTextureFailure();
				discardOpcode(opcode);
				return;
			}
			m_textureSceneEnabled = false;
			eWarning("[gEGLDC] texture scene unavailable; continuing with software blits");
		}
	}
	if (m_textureBatchPending && changesOnlyState(*opcode)) {
		gDC::exec(opcode);
		return;
	}
	// Fills draw into the retained scene without reading it back, so they must run before the sync below.
	if (m_gpuFillEnabled && !m_presenter.usingFallback() &&
		(opcode->opcode == gOpcode::fill || opcode->opcode == gOpcode::fillRegion ||
		 opcode->opcode == gOpcode::clear)) {
		gRegion clip = m_current_clip;
		if (opcode->opcode == gOpcode::fill) {
			eRect area = opcode->parm.fill->area;
			area.moveBy(m_current_offset);
			clip &= area;
		} else if (opcode->opcode == gOpcode::fillRegion) {
			gRegion area = opcode->parm.fillRegion->region;
			area.moveBy(m_current_offset);
			clip &= area;
		}
		const gRGB &color = opcode->opcode == gOpcode::clear ? m_background_color_rgb : m_foreground_color_rgb;
		if (clip.rects.empty()) {
			discardOpcode(opcode);
			return;
		}
		const bool hadPending = m_textureBatchPending;
		if (m_textureSceneEnabled && m_mainRegistrationProvider && prepareScene(false) &&
			m_presenter.fillScene(clip, color)) {
			markSceneDrawn(clip);
			++m_gpuFillCount;
			if (m_gpuFillCount == 1)
				eWarning("[gEGLDC] experimental retained GLES fills active");
			discardOpcode(opcode);
			return;
		}
		if (hadPending) {
			reportTextureFailure();
			discardOpcode(opcode);
			return;
		}
		if (m_presenter.fillSurface(*m_surface, clip, color)) {
			++m_gpuFillCount;
			if (m_gpuFillCount == 1)
				eWarning("[gEGLDC] experimental GLES fills active with CPU readback");
			discardOpcode(opcode);
			return;
		}
		m_gpuFillEnabled = false;
		eWarning("[gEGLDC] GLES fill failed; continuing with software drawing");
	}
	const bool presentRetainedScene = m_textureBatchPending && opcode->opcode == gOpcode::flush;
	// A retained flush presents the GPU scene, so the CPU readback can stay pending until something
	// reads the CPU surface. The fallback presenter reads the CPU surface, so it always syncs first.
	const bool deferReadback = presentRetainedScene && !m_presenter.usingFallback();
	// The presented scene must hold what the CPU drew during the batch.
	if (deferReadback && !uploadCpuDirty()) {
		reportTextureFailure();
		discardOpcode(opcode);
		return;
	}
	// Text that can draw its glyphs on the GPU syncs only when a glyph needs the CPU.
	const bool glyphText = opcode->opcode == gOpcode::renderText && hasGlyphLut();
	// Other drawing is done by the CPU. It stays in the pending batch when its area is known.
	if (!deferReadback && !glyphText && !prepareCpuOpcode(*opcode)) {
		discardOpcode(opcode);
		return;
	}
	// gRC flushes right after each spinner command. That flush must not use up a
	// pending fade, which belongs to the window that is still being painted.
	switch (opcode->opcode) {
	case gOpcode::enableSpinner:
		m_spinnerFlush = true;
		gDC::exec(opcode);
		m_spinnerActive.store(true);
		return;
	case gOpcode::incrementSpinner:
		m_spinnerFlush = true;
		if (!m_spinnerActive.load()) {
			gOpcode enable = {};
			enable.opcode = gOpcode::enableSpinner;
			gDC::exec(&enable);
			m_spinnerActive.store(true);
		} else
			gDC::exec(opcode);
		return;
	case gOpcode::disableSpinner:
		m_spinnerFlush = true;
		if (m_spinnerActive.exchange(false))
			gDC::exec(opcode);
		return;
	default:
		break;
	}
	const bool flush = opcode->opcode == gOpcode::flush;
	gDC::exec(opcode);
	if (flush) {
		dumpEGLTrafficStats();
		const bool spinnerFlush = std::exchange(m_spinnerFlush, false);
		// A spinner flush does not present, so a pending window effect would use a stale "before" scene.
		if (spinnerFlush && std::exchange(m_windowEffectPending, false)) {
			m_windowFadePending = false;
			m_presenter.discardWindowBefore();
		}
		if (spinnerFlush && !cancelSelectionMotion())
			return;
		// The selection bar draws from the retained scene and skips the deferred readback.
		// If it cannot, the normal present below runs with the same scene.
		const bool selectionPending = std::exchange(m_selectionPending, false);
		const bool selectionMotion = selectionPending && gSelectionMotion::enabled() && !spinnerFlush &&
			presentRetainedScene && m_gpuDrewLast && !m_presenter.usingFallback();
		if (selectionPending && !selectionMotion && !cancelSelectionMotion())
			return;
		// The window fade runs from the retained scene while a batch is pending and from the CPU
		// surface otherwise. The window effect draws from the retained scene as well.
		if (!spinnerFlush && m_windowFadePending && !m_windowEffectPending) {
			m_gpuDrewLast = false;
			if (!presentRetainedScene && !syncTextureBatch())
				return;
		}
		bool success = selectionMotion && m_presenter.beginSelectionMotion(m_selectionSpec);
		m_selectionSpec.releasePixmaps();
		if (selectionMotion && !success && !cancelSelectionMotion())
			return;
		if (!success && !spinnerFlush)
			success = presentWindowFade();
		if (!success)
			success = presentNormal(presentRetainedScene);
		updatePresentationState(success);
	}
}
