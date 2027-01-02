#ifndef __lib_gdi_egl_gselectionmotion_h
#define __lib_gdi_egl_gselectionmotion_h

#include <lib/gdi/erect.h>
#include <lib/gdi/gpixmap.h>
#include <lib/gdi/region.h>
#include <vector>

// Look of the moving selection bar: 1 to 16 gradient colours, or a selection pixmap.
struct gSelectionBarStyle {
	// With a pixmap: the colour painted below it, or none when that is not known.
	std::vector<gRGB> colors;
	ePtr<gPixmap> pixmap;
	eRect pixmapRect; // relative to the row, unscaled; the row cuts it
	bool pixmapBlend = false; // otherwise it is painted with an alpha test
	bool vertical = true;
	float radius = 0.0f;
	uint8_t edges = 15;

	gSelectionBarStyle() = default;
	gSelectionBarStyle(const gSelectionBarStyle &) = default;
	// ePtr only assigns from a non-const ePtr.
	gSelectionBarStyle &operator=(const gSelectionBarStyle &other) {
		colors = other.colors;
		pixmap = other.pixmap.operator->();
		pixmapRect = other.pixmapRect;
		pixmapBlend = other.pixmapBlend;
		vertical = other.vertical;
		radius = other.radius;
		edges = other.edges;
		return *this;
	}
};

// A translucent window in front of the list. It is blended over the moving bar.
struct gSelectionWindow {
	ePtr<gPixmap> picture;
	eRect rect;

	gSelectionWindow() = default;
	gSelectionWindow(const gSelectionWindow &) = default;
	gSelectionWindow &operator=(const gSelectionWindow &other) {
		picture = other.picture.operator->();
		rect = other.rect;
		return *this;
	}
};

struct gSelectionMotionSpec {
	eRect from;
	eRect to;
	unsigned long long source = 0;
	bool wrapped = false;
	int key_presses = 0;
	unsigned long long press_us = 0;
	unsigned long long previous_press_us = 0;
	gSelectionBarStyle bar;
	gRegion covered;
	gSelectionWindow window;

	void releasePixmaps() {
		bar.pixmap = nullptr;
		window.picture = nullptr;
	}
};

// Timing of the moving selection bar. No GL: the caller draws moving() each frame.
// Speed follows the key repeat, so a fast repeat keeps up and a backlog beyond two rows snaps.
class gSelectionMotion {
public:
	struct Step {
		bool reached = false;
		bool landing = false;
	};

	static void setSpeed(int speed);
	static void setListboxMode(int mode);
	static void setWindowAnimation(int animation);
	static bool enabled();
	static int rowDurationMs();
	static int span(const eRect &from, const eRect &to);
	static int distance(const eRect &first, const eRect &second);
	static int durationMs(int distance_px, int span_px);

	void start(const gSelectionMotionSpec &spec, unsigned long long now_us);
	void retarget(const gSelectionMotionSpec &spec, unsigned long long now_us);
	Step advance(unsigned long long now_us);

	const eRect &moving() const { return m_moving; }
	bool reached() const { return m_reached; }
	float velocity() const { return m_velocity; }
	float intervalMs() const { return m_interval_ms; }
	// 1..16 ms; 20 ms once after a wrap landing is held for one refresh.
	float nextFrameDelayMs() const;

private:
	static float wrapVelocity(float distance_px, int row_px);
	static float repeatVelocity(float distance_px, int row_px, float interval_ms, float configured);

	gSelectionMotionSpec m_spec;

	float m_x = 0.0f;
	float m_y = 0.0f;
	float m_target_x = 0.0f;
	float m_target_y = 0.0f;
	float m_velocity = 0.0f;
	float m_configured_velocity = 0.0f;
	unsigned long long m_target_us = 0;
	unsigned long long m_last_frame_us = 0;
	bool m_wrap_landing = false;
	bool m_landing_pending = false;
	bool m_snap_after_landing = false;
	bool m_landing_hold = false;
	float m_landing_x = 0.0f;
	float m_landing_y = 0.0f;
	bool m_reached = false;
	float m_interval_ms = 0.0f;
	eRect m_moving;
};

#endif
