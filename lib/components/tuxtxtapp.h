#ifndef __LIB_COMPONENTS_TUXTXTAPP_H__
#define __LIB_COMPONENTS_TUXTXTAPP_H__

#include <string>
#include <lib/base/ebase.h>
#include <lib/base/thread.h>
#include <lib/base/message.h>
#include <lib/python/python.h>
#include <lib/python/connections.h>

#if defined(ENABLE_GLES_SHADERS) && !defined(SWIG)
#include <lib/gdi/gmaindc.h>
#endif

class eTSMPEGDecoder;

class eTuxtxtApp: private eThread, public sigc::trackable
{
#if defined(ENABLE_GLES_SHADERS) && !defined(SWIG)
public:
	enum class FramebufferRestoreStatus {
		notStarted, pending, lockFailed, noDetectedErrors, restoreFailed,
		graphicsSuspendFailed, graphicsResumeFailed
	};
private:
	FramebufferRestoreStatus m_framebufferRestoreStatus = FramebufferRestoreStatus::notStarted;
	ePtr<gMainDC> m_visualMainDC;
	bool m_visualTransition = false;
	bool resumeVisualGraphics(bool framebufferRestored);
	void finishVisualTransition();
#endif
#ifndef SWIG
	int pid;
	int demux;
	bool enableTtCaching, uiRunning;
	const eTSMPEGDecoder *cacheOwner = nullptr;
	static eTuxtxtApp *instance;
	pthread_mutex_t cacheChangeLock;

	eFixedMessagePump<int> messagePump;
	void recvEvent(const int &evt);
	void finishUi();

	void thread();
	void thread_finished();
#endif
public:
	eTuxtxtApp();
	~eTuxtxtApp();
	static eTuxtxtApp *getInstance() { return instance; }
	int startUi();
	void initCache(bool debug=false);
	void freeCache(const eTSMPEGDecoder *owner = nullptr);
	void startCaching(int tpid, int tdemux, const eTSMPEGDecoder *owner = nullptr);
	void stopCaching(const eTSMPEGDecoder *owner = nullptr);
	void resetPid() { pid = 0; demux = 0; }
	void setEnableTtCachingOnOff( int onoff );
	void handleKey( int key );
	PSignal0<void> appClosed;
#if defined(ENABLE_GLES_SHADERS) && !defined(SWIG)
	// Main thread only. Serialize starts through all appClosed callbacks; the
	// status resets on each start. No detected errors does not confirm release.
	FramebufferRestoreStatus framebufferRestoreStatus() const { return m_framebufferRestoreStatus; }
#endif
};

#endif // __LIB_COMPONENTS_TUXTXTAPP_H__
