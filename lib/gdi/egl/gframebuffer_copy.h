#pragma once

#include <cstddef>
#include <lib/gdi/gpixmap.h>

// Copy an independent CPU ARGB8888 surface to one or two mapped framebuffer
// pages. The caller verifies the device's pixel layout and owns all storage.
bool copyFramebufferPages(const gUnmanagedSurface &source,
	const gUnmanagedSurface &page, const gUnmanagedSurface *secondPage,
	void *mapping, size_t mappingSize);
