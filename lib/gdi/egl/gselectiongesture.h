#ifndef __lib_gdi_egl_gselectiongesture_h
#define __lib_gdi_egl_gselectiongesture_h

#include <lib/gdi/egl/gselectionmotion.h>

// Selection gesture state across paint cycles. No GL: the DC owns the copies and draws.
class gSelectionGesture {
public:
	// The newest queued spec wins; a superseded spec is replaced, not run.
	void queue(const gSelectionMotionSpec &spec, unsigned long long source);
	bool hasPending() const { return m_pending; }
	eRect pendingBounds() const;
	bool takePending(gSelectionMotionSpec &spec, unsigned long long &source);
	void dropPending();
	// Source 0 matches any list.
	void dropPending(unsigned long long source);

	// Frames pause from a cycle's first draw until its flush.
	void markRepaint() { m_repaint_pending = true; }
	void clearRepaint() { m_repaint_pending = false; }
	bool repaintPending() const { return m_repaint_pending; }
	// Another window drew over the list: no gesture for the rest of the cycle.
	void interruptCycle() { dropPending(); m_interrupted = true; }
	bool interrupted() const { return m_interrupted; }
	void endCycle();

	// Only the first draw of a cycle sees the complete pre-paint scene.
	bool needsBeforeCapture();

	// Scene texture from the previous flush, kept until the next cycle needs it.
	void setBefore(unsigned int texture) { m_before_texture = texture; m_before_ready = true; }
	bool beforeReady() const { return m_before_ready && m_before_texture; }
	unsigned int takeBefore();

	// Bounds of the preserved surface: the listbox plus the moving bar, clipped to the screen.
	static eRect boundsFor(const eRect &listbox, const eRect &move, const eRect &screen);
	void beginDamage(const eRect &bounds, const eRect &damage) { m_bounds = bounds; m_damage = damage; }
	bool covers(const eRect &bounds) const { return m_bounds.contains(bounds); }
	const eRect &bounds() const { return m_bounds; }
	const eRect &damage() const { return m_damage; }
	void addDamage(const eRect &rect) { m_damage |= rect; }
	void noteDirty(const eRect &painted) { m_dirty |= painted & m_bounds; }
	const eRect &dirty() const { return m_dirty; }

	// Restore the surface behind the bar once per cycle; empty when there is nothing to restore.
	struct BarRestore {
		unsigned int texture = 0;
		eRect damage;
	};
	BarRestore takeErase(unsigned int after);

	// Everything but the pending spec.
	void reset();
	void resetDamage();

private:
	bool m_pending = false;
	gSelectionMotionSpec m_pending_spec;
	unsigned long long m_pending_source = 0;

	bool m_repaint_pending = false;
	bool m_interrupted = false;
	bool m_scene_paint_started = false;
	bool m_before_ready = false;
	unsigned int m_before_texture = 0;

	eRect m_bounds;
	eRect m_damage;
	bool m_bar_erased = false;
	eRect m_dirty;
};

#endif
