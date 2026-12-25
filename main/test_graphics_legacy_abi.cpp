#include <lib/gdi/gpixmap.h>
#include <lib/gdi/gfont.h>
#include <lib/gdi/region.h>

#include <cassert>
#include <cstddef>
#include <stack>
#include <vector>

struct gOpcode;

// Snapshot of gDC from 0d4de00fa1eca6d65809861bb9eceea2352b44f7.
class gDC : public iObject
{
	DECLARE_REF(gDC);

protected:
	ePtr<gPixmap> m_pixmap;

	gColor m_foreground_color, m_background_color;
	gRGB m_foreground_color_rgb, m_background_color_rgb;
	ePtr<gFont> m_current_font;
	ePoint m_current_offset;

	std::vector<gRGB> m_gradient_colors;
	uint8_t m_gradient_orientation;
	bool m_gradient_alphablend;
	int m_gradient_fullSize;

	int m_radius;
	uint8_t m_radius_edges;

	gRGB m_border_color;
	int m_border_width;

	std::stack<gRegion> m_clip_stack;
	gRegion m_current_clip;

	ePtr<gPixmap> m_spinner_saved, m_spinner_temp;
	ePtr<gPixmap> *m_spinner_pic;
	eRect m_spinner_pos;
	int m_spinner_num, m_spinner_i;

	void discardOpcode(const gOpcode *opcode);
	virtual void fillTextBackground(const gRegion &clip);

public:
	virtual void exec(const gOpcode *opcode);
	gDC(gPixmap *pixmap);
	gDC();
	virtual ~gDC();
	gRegion &getClip() { return m_current_clip; }
	int getPixmap(ePtr<gPixmap> &pm)
	{
		pm = m_pixmap;
		return 0;
	}
	gRGB getRGB(gColor col);
	virtual eSize size() { return m_pixmap->size(); }
	virtual int islocked() const { return 0; }
	virtual bool isHardwareAccelerated() const { return false; }
	virtual void renderGlyph(const ePoint &pos, gPixmap *glyph_mask, const gRGB &color, const gRegion *textClip = nullptr);

	virtual void enableSpinner();
	virtual void disableSpinner();
	virtual void incrementSpinner();
	virtual void setSpinner(eRect pos, ePtr<gPixmap> *pic, int len);
};

namespace
{
class LegacyDC : public gDC
{
	bool *destroyed;

public:
	mutable unsigned int calls = 0;
	explicit LegacyDC(bool *destroyed) : destroyed(destroyed) {}
	~LegacyDC() override { *destroyed = true; }
	void exec(const gOpcode *) override { calls |= 1; }
	eSize size() override { calls |= 2; return eSize(123, 45); }
	int islocked() const override { calls |= 4; return 7; }
	bool isHardwareAccelerated() const override { calls |= 8; return true; }
	void renderGlyph(const ePoint &, gPixmap *, const gRGB &, const gRegion *) override { calls |= 16; }
	void enableSpinner() override { calls |= 32; }
	void disableSpinner() override { calls |= 64; }
	void incrementSpinner() override { calls |= 128; }
	void setSpinner(eRect, ePtr<gPixmap> *, int) override { calls |= 256; }
};
}

extern "C" std::size_t legacyDCSize() { return sizeof(gDC); }
extern "C" gDC *createLegacyDC(bool *destroyed) { return new LegacyDC(destroyed); }
extern "C" unsigned int legacyDCCalls(gDC *dc) { return static_cast<LegacyDC *>(dc)->calls; }
extern "C" void legacyRelease(gDC *dc) { dc->AddRef(); dc->Release(); }

extern "C" void legacyDispatch(gDC *dc)
{
	dc->exec(nullptr);
	assert(dc->size() == eSize(123, 45));
	assert(dc->islocked() == 7);
	assert(dc->isHardwareAccelerated());
	dc->renderGlyph(ePoint(0, 0), nullptr, gRGB(0, 0, 0), nullptr);
	dc->enableSpinner();
	dc->disableSpinner();
	dc->incrementSpinner();
	dc->setSpinner(eRect(0, 0, 1, 1), nullptr, 0);
}
