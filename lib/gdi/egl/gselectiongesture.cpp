#include <lib/gdi/egl/gselectiongesture.h>

void gSelectionGesture::queue(const gSelectionMotionSpec &spec, unsigned long long source) {
	m_pending = true;
	m_pending_spec = spec;
	m_pending_source = source;
}

eRect gSelectionGesture::pendingBounds() const {
	return m_pending_spec.from | m_pending_spec.to;
}

bool gSelectionGesture::takePending(gSelectionMotionSpec &spec, unsigned long long &source) {
	if (!m_pending)
		return false;
	spec = m_pending_spec;
	source = m_pending_source;
	m_pending = false;
	return true;
}

void gSelectionGesture::dropPending() {
	m_pending = false;
	m_pending_source = 0;
}

void gSelectionGesture::dropPending(unsigned long long source) {
	if (m_pending && (!source || m_pending_source == source))
		dropPending();
}

void gSelectionGesture::endCycle() {
	m_repaint_pending = false;
	m_interrupted = false;
	m_scene_paint_started = false;
	m_bar_erased = false;
	m_dirty = eRect();
}

bool gSelectionGesture::needsBeforeCapture() {
	const bool capture = !m_scene_paint_started && !beforeReady();
	m_scene_paint_started = true;
	return capture;
}

unsigned int gSelectionGesture::takeBefore() {
	const unsigned int texture = m_before_texture;
	m_before_texture = 0;
	m_before_ready = false;
	return texture;
}

eRect gSelectionGesture::boundsFor(const eRect &listbox, const eRect &move, const eRect &screen) {
	return listbox.empty() ? screen : (listbox | move) & screen;
}

gSelectionGesture::BarRestore gSelectionGesture::takeErase(unsigned int after) {
	if (!after || m_bar_erased || m_damage.empty())
		return {};
	m_bar_erased = true;
	return {after, m_damage};
}

void gSelectionGesture::reset() {
	m_repaint_pending = false;
	m_scene_paint_started = false;
	m_before_ready = false;
	m_before_texture = 0;
	resetDamage();
}

void gSelectionGesture::resetDamage() {
	m_bounds = eRect();
	m_damage = eRect();
	m_bar_erased = false;
	m_dirty = eRect();
}
