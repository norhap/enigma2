#pragma once

#include <lib/gdi/egl/gtexture_upload.h>
#include <lib/gdi/gpixmap.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

// Render-thread only, with the owning GL context current except for contextLost.
// Surface pixels and palette must remain stable during getTexture. Returned IDs
// are borrowed and must not be deleted or retained across cache operations.
class gTextureCache
{
	static constexpr size_t maxEntries = 64;

	struct Entry {
		int width = 0;
		int height = 0;
		int bpp = 0;
		bool hasPalette = false;
		size_t paletteSize = 0;
		std::unique_ptr<uint8_t[]> pixels;
		std::unique_ptr<gRGB[]> palette;
		GLuint texture = 0;
		size_t bytes = 0;
	};

	std::array<Entry, maxEntries> m_entries;
	size_t m_count = 0;
	size_t m_bytes = 0;

	bool deleteLast();

public:
	gTextureCache() = default;
	~gTextureCache();
	gTextureCache(const gTextureCache &) = delete;
	gTextureCache &operator=(const gTextureCache &) = delete;

	// Only 8-bit surfaces up to 262144 pixels are cached. For other formats or
	// larger surfaces, use uploadSurfaceTexture and manage its result separately.
	static bool canCache(const gUnmanagedSurface &surface);
	// Standard-blend sources may also reuse small 32-bit snapshots.
	static bool canCache32(const gUnmanagedSurface &surface);
	GLuint getTexture(const gUnmanagedSurface &surface);
	bool clear();
	// Call only after the owning context has been lost or destroyed.
	void contextLost();
};
