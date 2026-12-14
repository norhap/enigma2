#include <lib/gdi/grc.h>

#include <cstdio>

void testGraphicsABI(const char *pluginPath);

gRegion::gRegion() {}
gRegion::~gRegion() {}

DEFINE_REF(gDC)

gDC::gDC() : m_spinner_pic(nullptr) {}
gDC::gDC(gPixmap *pixmap) : gDC() { m_pixmap = pixmap; }
gDC::~gDC() { delete[] m_spinner_pic; }
void gDC::fillTextBackground(const gRegion &) {}
void gDC::exec(const gOpcode *) {}
void gDC::renderGlyph(const ePoint &, gPixmap *, const gRGB &, const gRegion *) {}
void gDC::enableSpinner() {}
void gDC::disableSpinner() {}
void gDC::incrementSpinner() {}
void gDC::setSpinner(eRect, ePtr<gPixmap> *, int) {}

int main(int argc, char **argv)
{
	if (argc != 2)
	{
		std::fprintf(stderr, "Usage: %s <legacy-test-plugin>\n", argv[0]);
		return 2;
	}
	testGraphicsABI(argv[1]);
	std::puts("Isolated graphics ABI test passed (mock gDC)");
	return 0;
}
