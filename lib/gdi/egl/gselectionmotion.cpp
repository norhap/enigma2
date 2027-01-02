#include <lib/gdi/egl/gselectionmotion.h>
#include <lib/base/eerror.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>

namespace {

std::atomic<int> s_speed{15};
std::atomic<int> s_listbox_mode{0};
std::atomic<int> s_window_animation{0};
constexpr int maxAnimatedRepeatRows = 2;

} // namespace

void gSelectionMotion::setSpeed(int speed) {
	s_speed.store(std::clamp(speed, 1, 100), std::memory_order_relaxed);
}

void gSelectionMotion::setListboxMode(int mode) {
	if (mode < 0 || mode > 2) {
		eWarning("[gSelectionMotion] invalid listbox animation mode %d", mode);
		return;
	}
	s_listbox_mode.store(mode, std::memory_order_relaxed);
}

void gSelectionMotion::setWindowAnimation(int animation) {
	s_window_animation.store(animation, std::memory_order_relaxed);
}

bool gSelectionMotion::enabled() {
	const int mode = s_listbox_mode.load(std::memory_order_relaxed);
	return mode == 1 || (mode == 2 && s_window_animation.load(std::memory_order_relaxed) != 0);
}

int gSelectionMotion::rowDurationMs() {
	return std::clamp(s_speed.load(std::memory_order_relaxed) * 7, 90, 210);
}

int gSelectionMotion::span(const eRect &from, const eRect &to) {
	return std::abs(to.x() - from.x()) > std::abs(to.y() - from.y())
		? from.width() : from.height();
}

int gSelectionMotion::distance(const eRect &first, const eRect &second) {
	return std::max(std::abs(second.x() - first.x()), std::abs(second.y() - first.y()));
}

int gSelectionMotion::durationMs(int distance_px, int span_px) {
	const int distance = std::max(1, distance_px);
	const int axis = std::max(1, span_px);
	const int rowDuration = rowDurationMs();
	// 300 ms at the slowest setting (210 ms rows), scaled with the row time.
	const int cap = rowDuration * 300 / 210;
	return std::clamp(rowDuration * distance / axis, 60, cap);
}

// Press interval, floored at the flush interval: a late flush slows the bar.
static float computeIntervalMs(const gSelectionMotionSpec &spec, unsigned long long flush_us, unsigned long long last_flush_us) {
	const unsigned long long press_us = (spec.press_us && spec.previous_press_us &&
		spec.press_us > spec.previous_press_us) ? spec.press_us - spec.previous_press_us : 0;
	const unsigned long long flush_delta = (last_flush_us && flush_us > last_flush_us) ?
		flush_us - last_flush_us : 0;
	const unsigned long long delta = std::max(press_us, flush_delta);
	return delta ? (float)delta / 1000.0f : 0.0f;
}

static bool repeatOverloaded(const gSelectionMotionSpec &spec, float distance, int row, float interval_ms) {
	if (distance <= maxAnimatedRepeatRows * row)
		return false;
	if (spec.key_presses > maxAnimatedRepeatRows)
		return true;
	// One key may skip hidden rows; snap only a fast repeat over a row behind.
	return spec.key_presses && interval_ms >= 1.0f &&
		interval_ms <= (float)gSelectionMotion::rowDurationMs() &&
		distance > gSelectionMotion::distance(spec.from, spec.to) + row;
}

// Same duration cap as the synchronous path.
float gSelectionMotion::wrapVelocity(float distance_px, int row_px) {
	const int duration = durationMs((int)std::lround(distance_px), row_px);
	return std::max(1.0f, distance_px) / (float)duration;
}

// Accelerates for at most two rows of lag; larger backlogs snap instead.
float gSelectionMotion::repeatVelocity(float distance_px, int row_px, float interval_ms, float configured) {
	if (interval_ms < 1.0f || interval_ms > (float)rowDurationMs()) {
		// Not a repeat: distance-scaled duration.
		const int duration = durationMs((int)std::lround(distance_px), row_px);
		return std::max(configured, distance_px / (float)duration);
	}
	const float bounded_distance = std::min(distance_px, (float)(maxAnimatedRepeatRows * std::max(1, row_px)));
	return std::max(configured, bounded_distance / interval_ms);
}

void gSelectionMotion::start(const gSelectionMotionSpec &spec, unsigned long long now_us) {
	m_spec = spec;
	m_spec.bar.pixmap = nullptr; // only the timing is used here
	m_landing_pending = false;
	m_snap_after_landing = false;
	m_landing_hold = false;
	m_wrap_landing = false;
	m_reached = false;
	m_last_frame_us = now_us;
	m_x = m_spec.from.x();
	m_y = m_spec.from.y();
	m_target_x = m_spec.to.x();
	m_target_y = m_spec.to.y();

	const float interval_ms = computeIntervalMs(m_spec, now_us, 0);
	m_interval_ms = interval_ms;
	m_target_us = now_us;

	const int row = std::max(1, span(m_spec.from, m_spec.to));
	const float distance = (float)gSelectionMotion::distance(m_spec.from, m_spec.to);
	m_configured_velocity = (float)row / (float)rowDurationMs();

	const bool rapid = interval_ms >= 1.0f && interval_ms <= (float)rowDurationMs();
	if ((m_spec.wrapped && rapid) || repeatOverloaded(m_spec, distance, row, interval_ms)) {
		m_x = m_spec.to.x();
		m_y = m_spec.to.y();
		m_velocity = m_configured_velocity;
	} else if (m_spec.wrapped) {
		// A spec arriving before the sweep lands shows the wrap row first.
		m_velocity = wrapVelocity(distance, row);
		m_wrap_landing = true;
	} else {
		m_velocity = repeatVelocity(distance, row, interval_ms, m_configured_velocity);
	}
	m_moving = eRect((int)std::lround(m_x), (int)std::lround(m_y), m_spec.from.width(), m_spec.from.height());
}

void gSelectionMotion::retarget(const gSelectionMotionSpec &spec, unsigned long long now_us) {
	// An unlanded wrap shows its row before following a repeat.
	const bool landing = m_wrap_landing;
	const float wrap_x = m_target_x;
	const float wrap_y = m_target_y;
	m_wrap_landing = false;
	if (landing) {
		m_landing_pending = true;
		m_landing_x = wrap_x;
		m_landing_y = wrap_y;
		// Velocity from the wrap row, not the interrupted sweep.
		m_x = wrap_x;
		m_y = wrap_y;
	}

	m_spec = spec;
	m_spec.bar.pixmap = nullptr; // only the timing is used here
	m_reached = false;
	m_last_frame_us = now_us;

	const float interval_ms = computeIntervalMs(spec, now_us, m_target_us);
	m_interval_ms = interval_ms;
	m_target_us = now_us;

	const int row = std::max(1, span(spec.from, spec.to));
	m_configured_velocity = static_cast<float>(row) / rowDurationMs();
	m_target_x = spec.to.x();
	m_target_y = spec.to.y();
	const float distance = std::max(std::abs(m_target_x - m_x), std::abs(m_target_y - m_y));
	const bool snapped = spec.wrapped || repeatOverloaded(spec, distance, row, interval_ms);
	m_snap_after_landing = landing && snapped;
	if (snapped) {
		m_x = spec.to.x();
		m_y = spec.to.y();
	}

	m_velocity = snapped
		? m_configured_velocity
		: repeatVelocity(distance, row, interval_ms, m_configured_velocity);
}

gSelectionMotion::Step gSelectionMotion::advance(unsigned long long now_us) {
	Step step;

	if (m_landing_pending) {
		// Not reached: the caller must draw the wrap row first.
		m_landing_pending = false;
		m_x = m_landing_x;
		m_y = m_landing_y;
		m_last_frame_us = now_us;
		m_reached = false;
		m_moving = eRect((int)std::lround(m_x), (int)std::lround(m_y),
			m_spec.from.width(), m_spec.from.height());
		step.landing = true;
		if (m_snap_after_landing) {
			m_x = m_target_x;
			m_y = m_target_y;
			m_snap_after_landing = false;
			m_landing_hold = true;
		}
		return step;
	}
	m_landing_hold = false;

	// Capped so a stalled frame does not teleport the bar.
	const float dt = m_last_frame_us
		? std::min(50.0f, (float)(now_us - m_last_frame_us) / 1000.0f) : 0.0f;
	m_last_frame_us = now_us;
	const float step_px = m_velocity * dt;
	const float dx = m_target_x - m_x;
	const float dy = m_target_y - m_y;
	m_x += std::max(-step_px, std::min(step_px, dx));
	m_y += std::max(-step_px, std::min(step_px, dy));
	if (std::abs(m_target_x - m_x) < 0.5f)
		m_x = m_target_x;
	if (std::abs(m_target_y - m_y) < 0.5f)
		m_y = m_target_y;
	m_reached = m_x == m_target_x && m_y == m_target_y;
	if (m_reached)
		m_wrap_landing = false;

	m_moving = eRect((int)std::lround(m_x), (int)std::lround(m_y),
		m_spec.from.width(), m_spec.from.height());
	step.reached = m_reached;
	return step;
}

float gSelectionMotion::nextFrameDelayMs() const {
	// Hold the landing row for one refresh (20 ms covers 50 Hz).
	if (m_landing_hold)
		return 20.0f;
	if (m_reached)
		return 8.0f;
	if (m_velocity <= 0.0f)
		return 16.0f;
	const float remaining = std::max(std::abs(m_target_x - m_x), std::abs(m_target_y - m_y));
	return std::max(1.0f, std::min(16.0f, remaining / m_velocity));
}
