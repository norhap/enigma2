#include <lib/gdi/egl/gframebuffer_copy.h>
#include <lib/base/eerror.h>

#include <cstdint>
#include <cstring>
#include <limits>

namespace
{
bool extent(const gUnmanagedSurface &surface, size_t &bytes)
{
	if (!surface.data || surface.x <= 0 || surface.y <= 0 ||
		surface.bpp != 32 || surface.bypp != 4 || surface.stride <= 0 ||
		surface.x > surface.stride / 4)
		return false;
	const size_t rows = static_cast<size_t>(surface.y - 1);
	const size_t stride = static_cast<size_t>(surface.stride);
	const size_t width = static_cast<size_t>(surface.x) * 4;
	const size_t limit = static_cast<size_t>(std::numeric_limits<std::ptrdiff_t>::max());
	if (rows > (limit - width) / stride)
		return false;
	bytes = rows * stride + width;
	return reinterpret_cast<uintptr_t>(surface.data) <= std::numeric_limits<uintptr_t>::max() - bytes;
}

bool inside(const gUnmanagedSurface &page, size_t bytes, uintptr_t base, size_t size)
{
	const uintptr_t address = reinterpret_cast<uintptr_t>(page.data);
	return address >= base && address - base <= size && bytes <= size - (address - base);
}

bool overlap(uintptr_t a, size_t aBytes, uintptr_t b, size_t bBytes)
{
	return a < b + bBytes && b < a + aBytes;
}

void copyPage(const gUnmanagedSurface &source, const gUnmanagedSurface &page)
{
	const uint8_t *src = static_cast<const uint8_t *>(source.data);
	uint8_t *dst = static_cast<uint8_t *>(page.data);
	const size_t width = static_cast<size_t>(source.x) * 4;
	for (int y = 0; y < source.y; ++y)
		std::memcpy(dst + static_cast<size_t>(y) * page.stride,
			src + static_cast<size_t>(y) * source.stride, width);
}
}

bool copyFramebufferPages(const gUnmanagedSurface &source,
	const gUnmanagedSurface &page, const gUnmanagedSurface *secondPage,
	void *mapping, size_t mappingSize)
{
	size_t sourceBytes = 0, pageBytes = 0, secondBytes = 0;
	const uintptr_t base = reinterpret_cast<uintptr_t>(mapping);
	if (!mapping || mappingSize > std::numeric_limits<uintptr_t>::max() - base ||
		source.data_phys || !extent(source, sourceBytes) || !extent(page, pageBytes) ||
		page.x != source.x || page.y != source.y ||
		!inside(page, pageBytes, base, mappingSize) ||
		(secondPage && (!extent(*secondPage, secondBytes) ||
			secondPage->x != source.x || secondPage->y != source.y ||
			!inside(*secondPage, secondBytes, base, mappingSize)))) {
		eWarning("[gFramebufferCopy] invalid surface or framebuffer mapping");
		return false;
	}
	const uintptr_t src = reinterpret_cast<uintptr_t>(source.data);
	const uintptr_t first = reinterpret_cast<uintptr_t>(page.data);
	const uintptr_t second = secondPage ? reinterpret_cast<uintptr_t>(secondPage->data) : 0;
	if (overlap(src, sourceBytes, first, pageBytes) ||
		(secondPage && (overlap(src, sourceBytes, second, secondBytes) ||
			overlap(first, pageBytes, second, secondBytes)))) {
		eWarning("[gFramebufferCopy] source or framebuffer pages overlap");
		return false;
	}
	copyPage(source, page);
	if (secondPage)
		copyPage(source, *secondPage);
	return true;
}
