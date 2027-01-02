#include <lib/gdi/gfbdc.h>

#include <lib/base/init.h>
#include <lib/base/init_num.h>

#include <lib/gdi/accel.h>
#ifdef ENABLE_GLES_SHADERS
#include <lib/gdi/egl/gegl_dc.h>
#include <lib/gdi/egl/gframebuffer_copy.h>
#endif

#include <time.h>
#include <sys/time.h>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#ifdef USE_LIBVUGLES2
#include <vuplus_gles.h>
#endif

#ifdef HAVE_OSDANIMATION
#include <lib/base/cfile.h>
#endif

#if defined(CONFIG_ION) || defined(CONFIG_HISILICON_FB)
#include <lib/gdi/grc.h>

extern void bcm_accel_blit(
		int src_addr, int src_width, int src_height, int src_stride, int src_format,
		int dst_addr, int dst_width, int dst_height, int dst_stride,
		int src_x, int src_y, int width, int height,
		int dst_x, int dst_y, int dwidth, int dheight,
		int pal_addr, int flags);
#endif
#ifdef HAVE_HISILICON_ACCEL
extern void  dinobot_accel_register(void *p1,void *p2);
extern void  dinibot_accel_notify(void);
#endif

gFBDC::gFBDC() : gFBDC(true)
{
}

gFBDC::gFBDC(bool registerAsMain) : gMainDC(nullptr, registerAsMain)
{
	fb=new fbClass;
#ifndef CONFIG_ION
	if (!fb->Available())
		eFatal("[gFBDC] no framebuffer available");
#endif

	int xres;
	int yres;
	int bpp;
	fb->getMode(xres, yres, bpp);

	/* we can only use one of these three modes: */
	if (!((xres == 720 && yres == 576)
		|| (xres == 1280 && yres == 720)
		|| (xres == 1920 && yres == 1080)))
	{
		/* fallback to a decent default */
		xres = 720;
		yres = 576;
	}

	surface.clut.data = 0;
	setResolution(xres, yres); // default res

	reloadSettings();
}

gFBDC::~gFBDC()
{
	delete fb;
	delete[] surface.clut.data;
}

void gFBDC::calcRamp()
{
#if 0
	float fgamma=gamma ? gamma : 1;
	fgamma/=10.0;
	fgamma=1/log(fgamma);
	for (int i=0; i<256; i++)
	{
		float raw=i/255.0; // IIH, float.
		float corr=pow(raw, fgamma) * 256.0;

		int d=corr * (float)(256-brightness) / 256 + brightness;
		if (d < 0)
			d=0;
		if (d > 255)
			d=255;
		ramp[i]=d;

		rampalpha[i]=i*alpha/256;
	}
#endif
	for (int i=0; i<256; i++)
	{
		int d;
		d=i;
		d=(d-128)*(gamma+64)/(128+64)+128;
		d+=brightness-128; // brightness correction
		if (d<0)
			d=0;
		if (d>255)
			d=255;
		ramp[i]=d;

		rampalpha[i]=i*alpha/256;
	}

	rampalpha[255]=255; // transparent BLEIBT bitte so.
}

void gFBDC::setPalette()
{
	if (!surface.clut.data)
		return;

	for (int i=0; i<256; ++i)
	{
		fb->CMAP()->red[i]=ramp[surface.clut.data[i].r]<<8;
		fb->CMAP()->green[i]=ramp[surface.clut.data[i].g]<<8;
		fb->CMAP()->blue[i]=ramp[surface.clut.data[i].b]<<8;
		fb->CMAP()->transp[i]=rampalpha[surface.clut.data[i].a]<<8;
	}
	fb->PutCMAP();
}

void gFBDC::exec(const gOpcode *o)
{
	switch (o->opcode)
	{
	case gOpcode::setPalette:
	{
		gDC::exec(o);
		setPalette();
		break;
	}
	case gOpcode::flip:
	{
		if (surface_back.data_phys)
		{
			gUnmanagedSurface s(surface);
			surface = surface_back;
			surface_back = s;

			if (surface.data_phys > surface_back.data_phys)
				fb->setOffset(surface_back.y);
			else
				fb->setOffset(0);
		}
		break;
	}
	case gOpcode::waitVSync:
	{
		static timeval l;
		static int t;
		timeval now;

		if (t == 1000)
		{
			gettimeofday(&now, 0);

			int diff = (now.tv_sec - l.tv_sec) * 1000 + (now.tv_usec - l.tv_usec) / 1000;
			eDebug("[gFBDC] %d ms latency (%d fps)", diff, t * 1000 / (diff ? diff : 1));
			l = now;
			t = 0;
		}

		++t;

		fb->blit();
		fb->waitVSync();
		break;
	}
	case gOpcode::flush:
#ifdef USE_LIBVUGLES2
		if (gles_is_animation())
			gles_do_animation();
		else
			fb->blit();
		gles_flush();
#else
		fb->blit();
#endif
#ifdef CONFIG_ION
		if (surface_back.data_phys)
		{
			gUnmanagedSurface s(surface);
			surface = surface_back;
			surface_back = s;

			fb->waitVSync();
			if (surface.data_phys > surface_back.data_phys)
			{
				fb->setOffset(0);
			}
			else
			{
				fb->setOffset(surface_back.y);
			}
			bcm_accel_blit(
				surface_back.data_phys, surface_back.x, surface_back.y, surface_back.stride, 0,
				surface.data_phys, surface.x, surface.y, surface.stride,
				0, 0, surface.x, surface.y,
				0, 0, surface.x, surface.y,
				0, 0);
		}
#endif
#if defined(CONFIG_HISILICON_FB)
		if(islocked()==0)
		{
			bcm_accel_blit(
				surface.data_phys, surface.x, surface.y, surface.stride, 0,
				surface_back.data_phys, surface_back.x, surface_back.y, surface_back.stride,
				0, 0, surface.x, surface.y,
				0, 0, surface.x, surface.y,
				0, 0);
		}
#endif
#ifdef HAVE_HISILICON_ACCEL
		dinibot_accel_notify();
#endif
		break;
	case gOpcode::sendShow:
	{
#ifdef HAVE_OSDANIMATION
		CFile::writeIntHex("/proc/stb/fb/animation_mode", 0x01);
#endif
#ifdef USE_LIBVUGLES2
		gles_set_buffer((unsigned int *)surface.data);
		gles_set_animation(1, o->parm.setShowHideInfo->point.x(), o->parm.setShowHideInfo->point.y(), o->parm.setShowHideInfo->size.width(), o->parm.setShowHideInfo->size.height());
#endif
		delete o->parm.setShowHideInfo;
		break;
	}
	case gOpcode::sendHide:
	{
#ifdef HAVE_OSDANIMATION
		CFile::writeIntHex("/proc/stb/fb/animation_mode", 0x10);
#endif
#ifdef USE_LIBVUGLES2
		gles_set_buffer((unsigned int *)surface.data);
		gles_set_animation(0, o->parm.setShowHideInfo->point.x(), o->parm.setShowHideInfo->point.y(), o->parm.setShowHideInfo->size.width(), o->parm.setShowHideInfo->size.height());
#endif
		delete o->parm.setShowHideInfo;
		break;
	}
#ifdef USE_LIBVUGLES2
	case gOpcode::sendShowItem:
	{
		gles_set_buffer((unsigned int *)surface.data);
		gles_set_animation_listbox(o->parm.setShowItemInfo->dir, o->parm.setShowItemInfo->point.x(), o->parm.setShowItemInfo->point.y(), o->parm.setShowItemInfo->size.width(), o->parm.setShowItemInfo->size.height());
		delete o->parm.setShowItemInfo;
		break;
	}
	case gOpcode::setFlush:	
	{
		gles_set_flush(o->parm.setFlush->enable);
		delete o->parm.setFlush;
		break;
	}
	case gOpcode::setView:
	{
		gles_viewport(o->parm.setViewInfo->size.width(), o->parm.setViewInfo->size.height(), fb->Stride());
		delete o->parm.setViewInfo;
		break;
	}
#endif
	default:
		gDC::exec(o);
		break;
	}
}

#ifdef ENABLE_GLES_SHADERS
bool gFBDC::presentEGLFallback(const gUnmanagedSurface &source)
{
#if defined(CONFIG_ION) || defined(CONFIG_HISILICON_FB) || defined(USE_LIBVUGLES2)
	eWarning("[gFBDC] EGL fallback is unsupported with the current framebuffer acceleration");
	return false;
#else
	if (!fb->supportsEGLFallback32()) {
		eWarning("[gFBDC] framebuffer is locked or not in a supported ARGB8888 mode");
		return false;
	}
	int width, height, bpp;
	fb->getMode(width, height, bpp);
	if (width != surface.x || height != surface.y || bpp != surface.bpp ||
		fb->Stride() != static_cast<unsigned int>(surface.stride)) {
		eWarning("[gFBDC] framebuffer mode does not match the configured surface");
		return false;
	}
	const int pages = fb->getNumPages();
	if (!copyFramebufferPages(source, surface, pages == 2 ? &surface_back : nullptr,
		fb->lfb, static_cast<size_t>(fb->Available())))
		return false;
	if (fb->blitChecked() < 0) {
		eWarning("[gFBDC] EGL fallback framebuffer blit failed");
		return false;
	}
	return true;
#endif
}
#endif

void gFBDC::setAlpha(int a)
{
	alpha=a;

	calcRamp();
	setPalette();
}

void gFBDC::setBrightness(int b)
{
	brightness=b;

	calcRamp();
	setPalette();
}

void gFBDC::setGamma(int g)
{
	gamma=g;

	calcRamp();
	setPalette();
}

void gFBDC::setResolution(int xres, int yres, int bpp)
{
	if (m_pixmap && (surface.x == xres) && (surface.y == yres) && (surface.bpp == bpp)
	#if defined(CONFIG_HISILICON_FB)
		&& islocked()==0
	#endif
		)
		return;
#ifndef CONFIG_ION
	if (gAccel::getInstance())
		gAccel::getInstance()->releaseAccelMemorySpace();
#else
	gRC *grc = gRC::getInstance();
	if (grc)
		grc->lock();
#endif
	if (fb->SetMode(xres, yres, bpp) == fbClass::fixedInfoFailure) {
		eLog(0, "[gFBDC] fixed framebuffer information unavailable; terminating");
		::_exit(EXIT_FAILURE);
	}

	surface.x = xres;
	surface.y = yres;
	surface.bpp = bpp;
	surface.bypp = bpp / 8;
	surface.stride = fb->Stride();
	surface.data = fb->lfb;
	surface.data_phys = fb->getPhysAddr();
	memset(surface.data, 0x00, surface.stride * surface.y); // clear

	int fb_size = surface.stride * surface.y;

	if (fb->getNumPages() > 1)
	{
		surface_back = surface;
		surface_back.data = fb->lfb + fb_size;
		surface_back.data_phys = surface.data_phys + fb_size;
		memset(surface_back.data, 0x00, surface_back.stride * surface_back.y); // clear
		fb_size *= 2;
	}
	else
	{
		surface_back.data = 0;
		surface_back.data_phys = 0;
	}
	
	eDebug("[gFBDC] resolution: %d x %d x %d (stride: %d) pages: %d", surface.x, surface.y, surface.bpp, fb->Stride(), fb->getNumPages());

#ifndef CONFIG_ION
	/* accel is already set in fb.cpp */
	eDebug("[gFBDC] %dkB available for acceleration surfaces.", (fb->Available() - fb_size)/1024);
	if (gAccel::getInstance())
		gAccel::getInstance()->setAccelMemorySpace(fb->lfb + fb_size, surface.data_phys + fb_size, fb->Available() - fb_size);
#endif
#ifdef HAVE_HISILICON_ACCEL
	dinobot_accel_register(&surface,&surface_back);
#endif
	if (!surface.clut.data)
	{
		surface.clut.colors = 256;
		surface.clut.data = new gRGB[surface.clut.colors];
		memset(static_cast<void*>(surface.clut.data), 0, sizeof(*surface.clut.data)*surface.clut.colors);
	}

	surface_back.clut = surface.clut;

#if defined(CONFIG_HISILICON_FB)
	if(islocked()==0)
	{
		gUnmanagedSurface s(surface);
		surface = surface_back;
		surface_back = s;
	}
#endif

	m_pixmap = new gPixmap(&surface);

#ifdef CONFIG_ION
	if (grc)
		grc->unlock();
#endif
}

void gFBDC::saveSettings()
{
}

void gFBDC::reloadSettings()
{
	alpha=255;
	gamma=128;
	brightness=128;

	calcRamp();
	setPalette();
}

#ifdef ENABLE_GLES_SHADERS
namespace
{
bool autoFramebufferUnpublished = false;
bool autoFramebufferStarted = false;

bool registerAutoFramebufferAsMain()
{
	autoFramebufferStarted = true;
	return !autoFramebufferUnpublished;
}

class gFBDCAutoInitDC : public gFBDC
{
public:
	gFBDCAutoInitDC() : gFBDC(registerAutoFramebufferAsMain()) {}
};
}

bool prepareEGLFramebufferAutoInit()
{
	if (autoFramebufferUnpublished) {
		eWarning("[gFBDC] unpublished automatic framebuffer is already selected");
		return false;
	}
	ePtr<gMainDC> current;
	if (autoFramebufferStarted || gRC::getInstance() ||
		gMainDC::getInstance(current) == 0) {
		eWarning("[gFBDC] cannot select unpublished framebuffer after graphics startup");
		return false;
	}
	autoFramebufferUnpublished = true;
	return true;
}

eAutoInitPtr<gFBDCAutoInitDC> init_gFBDC(eAutoInitNumbers::graphic-1, "GFBDC");

bool getEGLFramebufferAutoInitSize(eSize &size)
{
	gFBDCAutoInitDC *framebuffer = init_gFBDC;
	if (!autoFramebufferUnpublished || !framebuffer) {
		eWarning("[gFBDC] unpublished automatic framebuffer is not available");
		return false;
	}
	const eSize current = framebuffer->size();
	if (current.width() <= 0 || current.height() <= 0) {
		eWarning("[gFBDC] unpublished automatic framebuffer has an invalid size");
		return false;
	}
	size = current;
	return true;
}

static bool getEGLFramebufferInitialSize(eSize &size, bool &scaled)
{
	if (!getEGLFramebufferAutoInitSize(size))
		return false;
	const char *scale = std::getenv("E2EGL_SCALE_SOFTWARE_RESOLUTION");
	scaled = scale && std::strcmp(scale, "1") == 0;
	const char *fullHD = std::getenv("E2EGL_NATIVE_FULLHD");
	if (fullHD && std::strcmp(fullHD, "0") != 0 && std::strcmp(fullHD, "1") != 0) {
		eWarning("[gFBDC] invalid E2EGL_NATIVE_FULLHD value");
		return false;
	}
	if (fullHD && std::strcmp(fullHD, "1") == 0) {
		if (!scaled) {
			eWarning("[gFBDC] native Full HD trial requires software resolution scaling");
			return false;
		}
		size = eSize(1920, 1080);
		eDebug("[gFBDC] requesting initial EGL window and software surface at 1920x1080");
	}
	return true;
}

bool createEGLFramebufferTrialDC(gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out)
{
	eSize size;
	bool scaled = false;
	return getEGLFramebufferInitialSize(size, scaled) &&
		gEGLDC::createSupervisedSoftwareDC(size, notifier, out, scaled);
}

bool createEGLFramebufferDirectDC(gEGLTrialStopSignal &stopSignal, ePtr<gEGLDC> &out)
{
	eSize size;
	bool scaled = false;
	return getEGLFramebufferInitialSize(size, scaled) &&
		gEGLDC::createDirectSoftwareDC(size, stopSignal, out, scaled);
}

static EGLFramebufferTrialStartResult selectEGLFramebufferDC(gRC &rc, INativeWindowProvider &provider,
	ePtr<gEGLDC> &out)
{
	switch (out->startAsMain(rc, provider)) {
	case gEGLDC::MainStartResult::selected:
		return EGLFramebufferTrialStartResult::selected;
	case gEGLDC::MainStartResult::mainPresent:
		return EGLFramebufferTrialStartResult::mainPresent;
	case gEGLDC::MainStartResult::invalidState:
		return EGLFramebufferTrialStartResult::invalidState;
	case gEGLDC::MainStartResult::failedStopped:
		return EGLFramebufferTrialStartResult::failedStopped;
	case gEGLDC::MainStartResult::cleanupPending:
		return EGLFramebufferTrialStartResult::cleanupPending;
	}
	eWarning("[gFBDC] unexpected EGL trial startup result");
	return EGLFramebufferTrialStartResult::invalidState;
}

EGLFramebufferTrialStartResult startEGLFramebufferTrial(gRC &rc, INativeWindowProvider &provider,
	gEGLTrialNotifier &notifier, ePtr<gEGLDC> &out)
{
	if (out)
		return EGLFramebufferTrialStartResult::outputNotEmpty;
	if (!createEGLFramebufferTrialDC(notifier, out))
		return EGLFramebufferTrialStartResult::preparationFailed;
	return selectEGLFramebufferDC(rc, provider, out);
}

EGLFramebufferTrialStartResult startEGLFramebufferDirect(gRC &rc, INativeWindowProvider &provider,
	gEGLTrialStopSignal &stopSignal, ePtr<gEGLDC> &out)
{
	if (out)
		return EGLFramebufferTrialStartResult::outputNotEmpty;
	if (!createEGLFramebufferDirectDC(stopSignal, out))
		return EGLFramebufferTrialStartResult::preparationFailed;
	return selectEGLFramebufferDC(rc, provider, out);
}

#ifdef E2_TEST_GFBDC_AUTO_INIT
void testStartFramebufferAutoInit()
{
	init_gFBDC.startForTest();
}

void testStopFramebufferAutoInit()
{
	init_gFBDC.stopForTest();
}

bool testResizeFramebufferAutoInit(int width, int height)
{
	gFBDCAutoInitDC *framebuffer = init_gFBDC;
	if (!framebuffer)
		return false;
	framebuffer->setResolution(width, height);
	return true;
}
#endif
#else
eAutoInitPtr<gFBDC> init_gFBDC(eAutoInitNumbers::graphic-1, "GFBDC");
#endif

#ifdef HAVE_OSDANIMATION
void setAnimation_current(int a) {
#ifdef ENABLE_GLES_SHADERS
	gSelectionMotion::setWindowAnimation(a);
#endif
	switch (a) {
		case 1:
			CFile::writeStr("/proc/stb/fb/animation_current", "simplefade");
			break;
		case 2:
			CFile::writeStr("/proc/stb/fb/animation_current", "simplezoom");
			break;
		case 3:
			CFile::writeStr("/proc/stb/fb/animation_current", "growdrop");
			break;
		case 4:
			CFile::writeStr("/proc/stb/fb/animation_current", "growfromleft");
			break;
		case 5:
			CFile::writeStr("/proc/stb/fb/animation_current", "extrudefromleft");
			break;
		case 6:
			CFile::writeStr("/proc/stb/fb/animation_current", "popup");
			break;
		case 7:
			CFile::writeStr("/proc/stb/fb/animation_current", "slidedrop");
			break;
		case 8:
			CFile::writeStr("/proc/stb/fb/animation_current", "slidefromleft");
			break;
		case 9:
			CFile::writeStr("/proc/stb/fb/animation_current", "slidelefttoright");
			break;
		case 10:
			CFile::writeStr("/proc/stb/fb/animation_current", "sliderighttoleft");
			break;
		case 11:
			CFile::writeStr("/proc/stb/fb/animation_current", "slidetoptobottom");
			break;
		case 12:
			CFile::writeStr("/proc/stb/fb/animation_current", "zoomfromleft");
			break;
		case 13:
			CFile::writeStr("/proc/stb/fb/animation_current", "zoomfromright");
			break;
		case 14:
			CFile::writeStr("/proc/stb/fb/animation_current", "stripes");
			break;
		default:
			CFile::writeStr("/proc/stb/fb/animation_current", "disable");
			break;
	}
}

void setAnimation_speed(int speed) {
#ifdef ENABLE_GLES_SHADERS
	gSelectionMotion::setSpeed(speed);
#endif
	CFile::writeInt("/proc/stb/fb/animation_speed", speed);
}

void setAnimation_current_listbox(int a) {
#ifdef ENABLE_GLES_SHADERS
	gSelectionMotion::setListboxMode(a);
#else
	(void)a;
#endif
}
#endif
