#ifndef __FB_H
#define __FB_H

#include <lib/base/eerror.h>
#include <linux/fb.h>

#ifndef FB_DEV
# define FB_DEV "/dev/fb0"
#endif

class fbClass
{
	int fbFd;
	int xRes, yRes, stride, bpp;
	int available;
	struct fb_var_screeninfo screeninfo;
	fb_cmap cmap;
	uint16_t red[256], green[256], blue[256], trans[256];
	static fbClass *instance;
	int locked;

	int m_manual_blit;
	int m_number_of_pages;
	unsigned long m_phys_mem;
#ifdef SWIG
	fbClass(const char *fb=FB_DEV);
	~fbClass();
public:
#else
public:
	unsigned char *lfb;
#ifdef CONFIG_ION
	int m_accel_fd;
#endif
	void enableManualBlit();
	void disableManualBlit();
	int showConsole(int state);
	int SetMode(int xRes, int yRes, int bpp);
	void getMode(int &xres, int &yres, int &bpp);
	int Available() { return available; }

	int getNumPages() { return m_number_of_pages; }

	unsigned long getPhysAddr() { return m_phys_mem; }

	int setOffset(int off);
	int waitVSync();
	void blit();
#ifdef ENABLE_GLES_SHADERS
	int blitChecked();
	bool supportsEGLFallback32() const;
	// Allows EGL resume after a rejected 32-bit palette, but never framebuffer fallback.
	// Does not establish external or display ownership.
	// Must be serialized with lock(), unlock() and all framebuffer users.
	bool unlockForEGL();
#endif
	unsigned int Stride() { return stride; }
	fb_cmap *CMAP() { return &cmap; }

	fbClass(const char *fb=FB_DEV);
	~fbClass();

			// low level gfx stuff
	int PutCMAP();
#endif
	enum { fixedInfoFailure = -2 };
	static fbClass *getInstance();

	int lock();
	void unlock();
	int islocked() { return locked; }
#ifdef ENABLE_GLES_SHADERS
private:
	void disableEGLFallback(bool blocksEGLResume = true);
#endif
};

#endif
