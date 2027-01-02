#pragma once

#include <lib/base/eerror.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// Diagnostics for GPU<->CPU traffic. Enabled with E2EGL_TRAFFIC_STATS=1.
struct gEGLTrafficStats {
	std::atomic<uint64_t> sceneUploadBytes{0}, sceneUploadOps{0};
	std::atomic<uint64_t> sceneReadBytes{0}, sceneReadOps{0};
	std::atomic<uint64_t> textureUploadBytes{0}, textureUploadOps{0};
	std::atomic<uint64_t> atlasUploadBytes{0}, atlasUploadOps{0};
	std::atomic<uint64_t> sceneCopyBytes{0}, sceneCopyOps{0};
	std::atomic<uint64_t> glyphDrawPixels{0}, glyphDrawOps{0};
	std::atomic<uint64_t> flushes{0};
};

struct gEGLTrafficCount {
	uint64_t units = 0, ops = 0;
};

struct gEGLTrafficSnapshot {
	gEGLTrafficCount sceneUpload, sceneRead, textureUpload, atlasUpload, sceneCopy, glyphDraw;
	uint64_t flushes = 0;
};

inline gEGLTrafficSnapshot snapshotEGLTraffic(const gEGLTrafficStats &s)
{
	const auto load = [](const std::atomic<uint64_t> &value) { return value.load(std::memory_order_relaxed); };
	return {{load(s.sceneUploadBytes), load(s.sceneUploadOps)},
		{load(s.sceneReadBytes), load(s.sceneReadOps)},
		{load(s.textureUploadBytes), load(s.textureUploadOps)},
		{load(s.atlasUploadBytes), load(s.atlasUploadOps)},
		{load(s.sceneCopyBytes), load(s.sceneCopyOps)},
		{load(s.glyphDrawPixels), load(s.glyphDrawOps)},
		load(s.flushes)};
}

class gEGLTrafficWindow {
	using Clock = std::chrono::steady_clock;
	Clock::time_point m_since;
	gEGLTrafficSnapshot m_previous;
	bool m_started = false;

public:
	bool sample(Clock::time_point now, const gEGLTrafficSnapshot &current,
		gEGLTrafficSnapshot &delta, uint64_t &elapsedMs)
	{
		if (!m_started) {
			m_started = true;
			m_since = now;
			return false;
		}
		const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_since);
		if (elapsed < std::chrono::seconds(5))
			return false;
		const auto difference = [](const gEGLTrafficCount &a, const gEGLTrafficCount &b) {
			return gEGLTrafficCount{a.units - b.units, a.ops - b.ops};
		};
		delta = {difference(current.sceneUpload, m_previous.sceneUpload),
			difference(current.sceneRead, m_previous.sceneRead),
			difference(current.textureUpload, m_previous.textureUpload),
			difference(current.atlasUpload, m_previous.atlasUpload),
			difference(current.sceneCopy, m_previous.sceneCopy),
			difference(current.glyphDraw, m_previous.glyphDraw),
			current.flushes - m_previous.flushes};
		elapsedMs = static_cast<uint64_t>(elapsed.count());
		m_previous = current;
		m_since = now;
		return true;
	}
};

inline gEGLTrafficStats &eglTrafficStats()
{
	static gEGLTrafficStats stats;
	return stats;
}

inline bool eglTrafficStatsEnabled()
{
	static const bool enabled = []() {
		const char *value = std::getenv("E2EGL_TRAFFIC_STATS");
		return value && std::strcmp(value, "1") == 0;
	}();
	return enabled;
}

inline void recordEGLTraffic(std::atomic<uint64_t> &bytes, std::atomic<uint64_t> &ops, uint64_t count)
{
	if (!eglTrafficStatsEnabled())
		return;
	bytes.fetch_add(count, std::memory_order_relaxed);
	ops.fetch_add(1, std::memory_order_relaxed);
}

// Called at flush; reports interval deltas after at least five seconds.
inline void dumpEGLTrafficStats()
{
	if (!eglTrafficStatsEnabled())
		return;
	gEGLTrafficStats &s = eglTrafficStats();
	s.flushes.fetch_add(1, std::memory_order_relaxed);
	static gEGLTrafficWindow window;
	gEGLTrafficSnapshot delta;
	uint64_t elapsedMs = 0;
	if (!window.sample(std::chrono::steady_clock::now(), snapshotEGLTraffic(s), delta, elapsedMs))
		return;
	eWarning("[gEGLTraffic] interval %llu ms, %llu flushes; CPU->GPU scene %llu batches/%llu bytes, "
		"textures %llu uploads/%llu bytes, glyph atlas %llu batches/%llu bytes; "
		"GPU->CPU scene %llu batches/%llu bytes; GPU->GPU copies %llu/%llu bytes; glyphs %llu draws/%llu pixels",
		static_cast<unsigned long long>(elapsedMs), static_cast<unsigned long long>(delta.flushes),
		static_cast<unsigned long long>(delta.sceneUpload.ops), static_cast<unsigned long long>(delta.sceneUpload.units),
		static_cast<unsigned long long>(delta.textureUpload.ops), static_cast<unsigned long long>(delta.textureUpload.units),
		static_cast<unsigned long long>(delta.atlasUpload.ops), static_cast<unsigned long long>(delta.atlasUpload.units),
		static_cast<unsigned long long>(delta.sceneRead.ops), static_cast<unsigned long long>(delta.sceneRead.units),
		static_cast<unsigned long long>(delta.sceneCopy.ops), static_cast<unsigned long long>(delta.sceneCopy.units),
		static_cast<unsigned long long>(delta.glyphDraw.ops), static_cast<unsigned long long>(delta.glyphDraw.units));
}
