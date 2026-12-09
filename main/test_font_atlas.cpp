#include <lib/gdi/accel.h>
#include <lib/gdi/gfont_atlas.h>

#include <cassert>
#include <cstdint>
#include <vector>

#ifdef NDEBUG
#error "Font atlas tests require assertions"
#endif

namespace
{
void checkPixels(gFontAtlas &atlas, const glyph_uv &uv, const std::vector<uint8_t> &expected)
{
	const gUnmanagedSurface &surface = *atlas.getPixmap()->surface;
	const int x = static_cast<int>(uv.u0 * surface.x + 0.5f);
	const int y = static_cast<int>(uv.v0 * surface.y + 0.5f);
	assert(uv.width * uv.height == static_cast<int>(expected.size()));
	const uint8_t *pixels = static_cast<const uint8_t *>(surface.data);
	for (int row = 0; row < uv.height; ++row)
		for (int col = 0; col < uv.width; ++col)
			assert(pixels[(y + row) * surface.stride + x + col] == expected[row * uv.width + col]);
}
}

void testFontAtlas()
{
	gAccel accel;
	gFontAtlas atlas;
	glyph_uv uv = {};
	uint8_t sample[] = {1, 2, 99, 3, 4, 99};
	assert(!atlas.addGlyph(1, 2, 2, 3, sample, uv));
	assert(atlas.init(8, 8));
	assert(!atlas.isDirty());
	assert(atlas.addGlyph(1, 2, 2, 3, sample, uv, false));
	checkPixels(atlas, uv, {1, 2, 3, 4});
	sample[0] = 9;
	checkPixels(atlas, uv, {1, 2, 3, 4});
	sample[0] = 1;
	assert(atlas.isDirty() && !atlas.getDirtyRects().empty());
	glyph_uv cached = {};
	assert(atlas.getGlyph(1, cached));
	assert(cached.u0 == uv.u0 && cached.v0 == uv.v0);
	atlas.clearDirty();
	assert(!atlas.isDirty() && atlas.getDirtyRects().empty());
	assert(atlas.addGlyph(6, 0, 0, 0, nullptr, uv, false));
	assert(uv.width == 0 && uv.height == 0 && !atlas.isDirty());

	const uint8_t reversed[] = {3, 4, 99, 1, 2, 99};
	assert(atlas.addGlyph(2, 2, 2, -3, reversed + 3, uv, false));
	checkPixels(atlas, uv, {1, 2, 3, 4});
	assert(!atlas.addGlyph(3, -1, 2, 0, sample, uv));
	assert(!atlas.addGlyph(3, 2, 2, 1, sample, uv));
	assert(!atlas.addGlyph(3, 2, 2, 2, nullptr, uv));
	assert(!atlas.addGlyph(3, 2048, 1, 0, sample, uv));
	assert(atlas.getGlyph(1, cached) && atlas.getGlyph(2, cached));
	assert(!atlas.init(2049, 8));
	assert(!atlas.init(-1, 8));
	assert(!atlas.init(0, 8));
	assert(atlas.getGlyph(1, cached));

	std::vector<uint8_t> large(7 * 7, 42);
	assert(!atlas.addGlyph(3, 7, 7, 7, large.data(), uv, false));
	assert(atlas.getGlyph(1, cached) && atlas.getPixmap()->size() == eSize(8, 8));
	assert(atlas.addGlyph(3, 7, 7, 7, large.data(), uv, true));
	assert(atlas.getPixmap()->size() == eSize(16, 16));
	assert(!atlas.getGlyph(1, cached));
	checkPixels(atlas, uv, large);
	assert(!atlas.reduceSize());
	atlas.release();
	assert(!atlas.getPixmap() && !atlas.isDirty());

	gFontAtlas full;
	assert(full.init(2048, 2048));
	std::vector<uint8_t> huge(2047 * 2047, 17);
	assert(full.addGlyph(4, 2047, 2047, 2047, huge.data(), uv));
	full.clearDirty();
	assert(full.addGlyph(5, 1, 1, 1, sample, uv));
	assert(!full.getGlyph(4, cached) && full.getGlyph(5, cached));
	assert(full.getDirtyRect() == eRect(0, 0, 2048, 2048));
	checkPixels(full, uv, {1});
	assert(full.reduceSize());
	assert(full.getPixmap()->size() == eSize(1024, 1024));
	assert(!full.getGlyph(5, cached));
}
