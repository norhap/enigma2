#pragma once

#include <lib/base/eerror.h>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// Diagnostics for GPU<->CPU traffic. Enabled with E2EGL_TRAFFIC_STATS=1.
struct gEGLTrafficStats {
	std::atomic<uint64_t> sceneUploadBytes{0}, sceneUploadOps{0};
	std::atomic<uint64_t> sceneReadBytes{0}, sceneReadOps{0};
	std::atomic<uint64_t> textureUploadBytes{0}, textureUploadOps{0};
	std::atomic<uint64_t> sceneCopyBytes{0}, sceneCopyOps{0};
	std::atomic<uint64_t> glyphDrawBytes{0}, glyphDrawOps{0};
	std::atomic<uint64_t> flushes{0};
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

// Called once per flush; prints the running totals every 300 flushes.
inline void dumpEGLTrafficStats()
{
	if (!eglTrafficStatsEnabled())
		return;
	gEGLTrafficStats &s = eglTrafficStats();
	if (s.flushes.fetch_add(1, std::memory_order_relaxed) % 300 != 299)
		return;
	eDebug("[gEGLTraffic] GPU<-CPU scene upload %llu ops %llu bytes, readback %llu ops %llu bytes, "
		"texture upload %llu ops %llu bytes; GPU->GPU scene copy %llu ops %llu bytes; "
		"GPU glyph draws %llu ops %llu pixels",
		static_cast<unsigned long long>(s.sceneUploadOps.load()),
		static_cast<unsigned long long>(s.sceneUploadBytes.load()),
		static_cast<unsigned long long>(s.sceneReadOps.load()),
		static_cast<unsigned long long>(s.sceneReadBytes.load()),
		static_cast<unsigned long long>(s.textureUploadOps.load()),
		static_cast<unsigned long long>(s.textureUploadBytes.load()),
		static_cast<unsigned long long>(s.sceneCopyOps.load()),
		static_cast<unsigned long long>(s.sceneCopyBytes.load()),
		static_cast<unsigned long long>(s.glyphDrawOps.load()),
		static_cast<unsigned long long>(s.glyphDrawBytes.load()));
}
