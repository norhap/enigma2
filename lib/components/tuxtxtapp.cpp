#include <lib/components/tuxtxtapp.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/driver/rc.h>
#include <lib/gdi/lcd.h>
#include <lib/gdi/fb.h>
#include <lib/gui/ewidget.h>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/python/python.h>
#ifdef ENABLE_GLES_SHADERS
#include <lib/gdi/egl/gegl_dc.h>
#endif

extern "C" int tuxtxt_run_ui(int pid, int demux);
extern "C" int tuxtxt_init();
extern "C" void tuxtxt_start(int tpid, int demux);
extern "C" int tuxtxt_stop();
extern "C" void tuxtxt_close();
extern "C" void tuxtxt_handlePressedKey(int key);

eAutoInitP0<eTuxtxtApp> init_eTuxtxtApp(eAutoInitNumbers::lowlevel, "Tuxtxt");
eTuxtxtApp *eTuxtxtApp::instance = NULL;

eTuxtxtApp::eTuxtxtApp() : pid(0), enableTtCaching(false), uiRunning(false), messagePump(eApp, 0, "eTuxtxtApp")
{
	CONNECT(messagePump.recv_msg, eTuxtxtApp::recvEvent);
	pthread_mutex_init( &cacheChangeLock, 0 );
	if (!instance)
		instance=this;
}

eTuxtxtApp::~eTuxtxtApp()
{
	if (instance==this)
		instance=0;
	kill();
	pthread_mutex_destroy( &cacheChangeLock );
}

void eTuxtxtApp::recvEvent(const int &evt)
{
	finishUi();
}

#ifdef ENABLE_GLES_SHADERS
bool eTuxtxtApp::resumeVisualGraphics(bool framebufferRestored)
{
	if (!m_visualMainDC)
		return true;
	gRC *rc = gRC::getInstance();
	gEGLDC *dc = findEGLDC(m_visualMainDC.operator->());
	if (!rc || !dc) {
		eWarning("[eTuxtxtApp] cannot resume EGL graphics after teletext");
		return false;
	}
	bool resumed = false;
	rc->invoke([&]() { resumed = dc->resumeAfterTeletext(framebufferRestored); });
	if (!resumed) {
		eWarning("[eTuxtxtApp] EGL graphics remain stopped after teletext");
		return false;
	}
	if (eWidgetDesktop *desktop = getDesktop(0))
		desktop->invalidate(gRegion(eRect(ePoint(0, 0), desktop->size())));
	else
		eWarning("[eTuxtxtApp] cannot request a desktop redraw after teletext");
	return true;
}

void eTuxtxtApp::finishVisualTransition()
{
	m_visualMainDC = nullptr;
	m_visualTransition = false;
}
#endif

void eTuxtxtApp::finishUi()
{
	pthread_mutex_lock( &cacheChangeLock );
	uiRunning = false;
	pthread_mutex_unlock( &cacheChangeLock );
	eDBoxLCD::getInstance()->unlock();
	eDBoxLCD::getInstance()->update();
#ifdef ENABLE_GLES_SHADERS
	m_framebufferRestoreStatus = fbClass::getInstance()->unlockForEGL() ?
		FramebufferRestoreStatus::noDetectedErrors : FramebufferRestoreStatus::restoreFailed;
	if (!resumeVisualGraphics(m_framebufferRestoreStatus == FramebufferRestoreStatus::noDetectedErrors) &&
		m_framebufferRestoreStatus == FramebufferRestoreStatus::noDetectedErrors)
		m_framebufferRestoreStatus = FramebufferRestoreStatus::graphicsResumeFailed;
#else
	fbClass::getInstance()->unlock();
#endif
	/* emit */appClosed();
#ifdef ENABLE_GLES_SHADERS
	finishVisualTransition();
#endif
}

int eTuxtxtApp::startUi()
{
#ifdef ENABLE_GLES_SHADERS
	if (m_visualTransition) {
		eWarning("[eTuxtxtApp] teletext graphics transition is already in progress");
		return -1;
	}
	m_framebufferRestoreStatus = FramebufferRestoreStatus::pending;
	ePtr<gMainDC> mainDC;
	if (!gMainDC::getInstance(mainDC)) {
		if (gEGLDC *dc = findEGLDC(mainDC.operator->())) {
			m_visualTransition = true;
			m_visualMainDC = mainDC;
			gRC *rc = gRC::getInstance();
			bool suspended = false;
			if (rc)
				rc->invoke([&]() { suspended = dc->suspendForTeletext(); });
			if (!suspended) {
				eWarning("[eTuxtxtApp] failed to suspend EGL graphics for teletext");
				m_framebufferRestoreStatus = FramebufferRestoreStatus::graphicsSuspendFailed;
				/* emit */appClosed();
				finishVisualTransition();
				return 0;
			}
		}
	}
#endif
	fbClass *fb = fbClass::getInstance();
	if (fb && fb->lock() >= 0)
	{
		eDBoxLCD::getInstance()->lock();
		pthread_mutex_lock( &cacheChangeLock );
		uiRunning = true;
		pthread_mutex_unlock( &cacheChangeLock );
		if (run() < 0)
		{
			eWarning("[eTuxtxtApp] failed to start teletext thread");
			finishUi();
		}
	}
	else
	{
#ifdef ENABLE_GLES_SHADERS
		m_framebufferRestoreStatus = FramebufferRestoreStatus::lockFailed;
		resumeVisualGraphics(false);
#endif
		if (!fb)
			eWarning("[eTuxtxtApp] framebuffer is unavailable");
		else
			eWarning("[eTuxtxtApp] framebuffer lock failed");
		/* emit */appClosed();
#ifdef ENABLE_GLES_SHADERS
		finishVisualTransition();
#endif
	}
	return 0;
}

void eTuxtxtApp::thread()
{
	hasStarted();
	tuxtxt_run_ui(pid, demux);
}

void eTuxtxtApp::thread_finished()
{
	messagePump.send(0);
}

void eTuxtxtApp::initCache(bool debug)
{
	tuxtxt_init();
}

// With FCC several primary decoders exist, only the caching one may stop or free the cache.
void eTuxtxtApp::freeCache(const eTSMPEGDecoder *owner)
{
	pthread_mutex_lock( &cacheChangeLock );
	if (!uiRunning && (!owner || owner == cacheOwner))
	{
		tuxtxt_close();
		pid = 0;
		cacheOwner = nullptr;
	}
	pthread_mutex_unlock( &cacheChangeLock );
}

void eTuxtxtApp::startCaching(int tpid, int tdemux, const eTSMPEGDecoder *owner)
{
	pid = tpid;
	demux = tdemux;
	cacheOwner = owner;
	if (enableTtCaching)
		tuxtxt_start(pid, demux);
}

void eTuxtxtApp::stopCaching(const eTSMPEGDecoder *owner)
{
	pthread_mutex_lock( &cacheChangeLock );
	if (!uiRunning && (!owner || owner == cacheOwner))
		tuxtxt_stop();

	pthread_mutex_unlock( &cacheChangeLock );
}

void eTuxtxtApp::setEnableTtCachingOnOff( int onoff )
{
	if (onoff && !enableTtCaching)		// Switch caching on
	{
		eDebug("[eTuxttxtApp] enable caching");
		enableTtCaching = true;
		if (pid)
		{
			initCache();
			startCaching(pid, demux, cacheOwner);
		}
	}
	else if (!onoff && enableTtCaching)	// Switch caching off
	{
		eDebug("[eTuxttxtApp] disable caching");
		enableTtCaching = false;
		int savePid = pid;
		freeCache();
		pid = savePid;
	}
}

void eTuxtxtApp::handleKey( int key )
{
	tuxtxt_handlePressedKey(key);
}
