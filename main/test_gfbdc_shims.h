#pragma once

#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/gdi/fb.h>
#include <lib/gdi/gpixmap.h>
#include <lib/gdi/gmaindc.h>
#include <lib/gdi/accel.h>
#include <lib/gdi/egl/gframebuffer_copy.h>

#include <vector>

class TestFramebuffer
{
	std::vector<unsigned char> m_data;
	fb_cmap m_cmap = {};
	uint16_t m_red[256] = {}, m_green[256] = {}, m_blue[256] = {}, m_trans[256] = {};
	bool m_locked = false;
	static TestFramebuffer *m_instance;
	static int m_live;
	static bool m_failFixedInfo;
public:
	enum { fixedInfoFailure = -2 };
	unsigned char *lfb;
	TestFramebuffer();
	~TestFramebuffer();
	static TestFramebuffer *getInstance() { return m_instance; }
	static int live() { return m_live; }
	static void failFixedInfo() { m_failFixedInfo = true; }
	int Available() { return static_cast<int>(m_data.size()); }
	void getMode(int &x, int &y, int &bpp) { x = 720; y = 576; bpp = 32; }
	int SetMode(int, int, int) { return m_failFixedInfo ? fixedInfoFailure : 0; }
	int getNumPages() { return 1; }
	unsigned long getPhysAddr() { return 0; }
	unsigned int Stride() { return 720 * 4; }
	fb_cmap *CMAP() { return &m_cmap; }
	int PutCMAP() { return 0; }
	int setOffset(int) { return 0; }
	int waitVSync() { return 0; }
	void blit() {}
	int blitChecked() { return 0; }
	bool supportsEGLFallback32() const { return !m_locked; }
	int lock() { if (m_locked) return -1; m_locked = true; return 1; }
	void unlock() { m_locked = false; }
	int islocked() const { return m_locked; }
};

template <typename T> class TestNoAutoInitPtr
{
	ePtr<T> m_instance;
public:
	TestNoAutoInitPtr(int, const char *) {}
	operator T*() { return m_instance; }
	void startForTest() { if (!m_instance) m_instance = new T(); }
	void stopForTest() { m_instance = nullptr; }
};

#define eAutoInitPtr TestNoAutoInitPtr
#define fbClass TestFramebuffer
#define gFBDC IsolatedgFBDC
#include <lib/gdi/gfbdc.h>
