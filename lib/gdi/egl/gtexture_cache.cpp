#include <lib/gdi/egl/gtexture_cache.h>
#include <lib/base/eerror.h>

#include <cstring>
#include <limits>
#include <new>
#include <utility>

namespace
{
const size_t maxPixels = 262144;
// Includes snapshot bytes and estimated texture pixels, not driver overhead.
const size_t maxBytes = 16 * 1024 * 1024;
}

gTextureCache::~gTextureCache()
{
	if (m_count)
		eWarning("[gTextureCache] destroyed without clearing textures or reporting context loss");
}

bool gTextureCache::deleteLast()
{
	Entry &entry = m_entries[m_count - 1];
	glDeleteTextures(1, &entry.texture);
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR)
		eWarning("[gTextureCache] failed to delete texture %u: 0x%x", entry.texture, error);
	m_bytes -= entry.bytes;
	entry = Entry();
	--m_count;
	return error == GL_NO_ERROR;
}

bool gTextureCache::canCache(const gUnmanagedSurface &surface)
{
	return surface.bpp == 8 && surface.x > 0 && surface.y > 0 &&
		static_cast<size_t>(surface.y) <= maxPixels / static_cast<size_t>(surface.x);
}

bool gTextureCache::canCache32(const gUnmanagedSurface &surface)
{
	return surface.bpp == 32 && surface.x > 0 && surface.y > 0 &&
		static_cast<size_t>(surface.y) <= maxPixels / static_cast<size_t>(surface.x);
}

GLuint gTextureCache::getTexture(const gUnmanagedSurface &surface)
{
	const int bytesPerPixel = surface.bpp == 8 ? 1 : surface.bpp == 32 ? 4 : 0;
	if (!bytesPerPixel || surface.bypp != bytesPerPixel || !surface.data ||
		surface.x <= 0 || surface.y <= 0 || surface.stride <= 0 ||
		surface.x > surface.stride / bytesPerPixel ||
		(surface.clut.data && (surface.clut.colors < 0 || surface.clut.colors > 256))) {
		eWarning("[gTextureCache] invalid or unsupported surface %dx%d bpp=%d stride=%d",
			surface.x, surface.y, surface.bpp, surface.stride);
		return 0;
	}

	const size_t width = static_cast<size_t>(surface.x);
	const size_t height = static_cast<size_t>(surface.y);
	const size_t rowBytes = width * static_cast<size_t>(bytesPerPixel);
	const size_t addressLimit = static_cast<size_t>(std::numeric_limits<std::ptrdiff_t>::max());
	if (height > maxPixels / width ||
		rowBytes > addressLimit ||
		(height - 1) > (addressLimit - rowBytes) / static_cast<size_t>(surface.stride)) {
		eWarning("[gTextureCache] surface %dx%d exceeds cache or address limit", surface.x, surface.y);
		return 0;
	}

	const bool hasPalette = surface.bpp == 8 && surface.clut.data != nullptr;
	const size_t paletteSize = hasPalette ? static_cast<size_t>(surface.clut.colors) : 0;
	const uint8_t *source = static_cast<const uint8_t *>(surface.data);
	for (size_t i = 0; i < m_count; ++i) {
		const Entry &entry = m_entries[i];
		if (entry.width != surface.x || entry.height != surface.y || entry.bpp != surface.bpp ||
			entry.hasPalette != hasPalette || entry.paletteSize != paletteSize)
			continue;
		bool equal = true;
		for (size_t y = 0; y < height && equal; ++y)
			equal = std::memcmp(entry.pixels.get() + y * rowBytes, source + y * surface.stride, rowBytes) == 0;
		for (size_t p = 0; p < paletteSize && equal; ++p)
			equal = entry.palette[p] == surface.clut.data[p];
		if (equal) {
			Entry hit = std::move(m_entries[i]);
			for (size_t j = i; j > 0; --j)
				m_entries[j] = std::move(m_entries[j - 1]);
			m_entries[0] = std::move(hit);
			return m_entries[0].texture;
		}
	}

	std::unique_ptr<uint8_t[]> pixels(new (std::nothrow) uint8_t[rowBytes * height]);
	std::unique_ptr<gRGB[]> palette;
	if (paletteSize)
		palette.reset(new (std::nothrow) gRGB[paletteSize]);
	if (!pixels || (paletteSize && !palette)) {
		eWarning("[gTextureCache] unable to allocate surface snapshot");
		return 0;
	}
	for (size_t y = 0; y < height; ++y)
		std::memcpy(pixels.get() + y * rowBytes, source + y * surface.stride, rowBytes);
	for (size_t p = 0; p < paletteSize; ++p)
		palette[p] = surface.clut.data[p];

	gUnmanagedSurface snapshot(surface.x, surface.y, surface.bpp);
	snapshot.data = pixels.get();
	gRGB emptyPalette;
	if (hasPalette) {
		snapshot.clut.data = paletteSize ? palette.get() : &emptyPalette;
		snapshot.clut.colors = static_cast<int>(paletteSize);
	}
	const GLuint texture = uploadSurfaceTexture(snapshot);
	if (!texture)
		return 0;

	const size_t bytes = surface.bpp == 32 ? rowBytes * height * 2 :
		width * height * (hasPalette ? 5 : 2) + paletteSize * sizeof(gRGB);
	while (m_count >= maxEntries || m_bytes > maxBytes - bytes) {
		if (!deleteLast()) {
			glDeleteTextures(1, &texture);
			const GLenum error = glGetError();
			if (error != GL_NO_ERROR)
				eWarning("[gTextureCache] failed to delete new texture %u: 0x%x", texture, error);
			return 0;
		}
	}
	for (size_t i = m_count; i > 0; --i)
		m_entries[i] = std::move(m_entries[i - 1]);
	Entry &entry = m_entries[0];
	entry.width = surface.x;
	entry.height = surface.y;
	entry.bpp = surface.bpp;
	entry.hasPalette = hasPalette;
	entry.paletteSize = paletteSize;
	entry.pixels = std::move(pixels);
	entry.palette = std::move(palette);
	entry.texture = texture;
	entry.bytes = bytes;
	++m_count;
	m_bytes += bytes;
	return texture;
}

bool gTextureCache::clear()
{
	bool success = true;
	while (m_count)
		if (!deleteLast())
			success = false;
	return success;
}

void gTextureCache::contextLost()
{
	while (m_count)
		m_entries[--m_count] = Entry();
	m_bytes = 0;
}
