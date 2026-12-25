#pragma once

#include <lib/gdi/region.h>
#include <cstddef>

// The region and its byte count must already be validated against the surface.
inline bool compactSceneReadback(const gRegion &clip, size_t bytes, eRect &bounds)
{
	size_t count = 0;
	for (const eRect &rect : clip.rects) {
		if (!rect.empty()) {
			bounds = count ? bounds | rect : rect;
			++count;
		}
	}
	if (count < 2)
		return false;
	const size_t boundingBytes = static_cast<size_t>(bounds.width()) *
		static_cast<size_t>(bounds.height()) * 4;
	if (boundingBytes <= bytes)
		return true;
	const size_t extra = boundingBytes - bytes;
	return extra <= bytes / 4 && extra <= 1024 * 1024;
}
