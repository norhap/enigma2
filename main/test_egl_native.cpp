#include <lib/gdi/egl/gegl_presenter.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/grc.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <cassert>
#include <cstdint>

#ifdef NDEBUG
#error "EGL native window tests require assertions"
#endif

namespace
{
class X11TestWindow : public INativeWindowProvider
{
	Display *m_display = nullptr;
	Window m_window = 0;

public:
	bool failInit = false;
	bool failSuspend = false;
	int initCalls = 0;
	int suspendCalls = 0;

	bool init(int width, int height) override
	{
		++initCalls;
		assert(!m_display && !m_window);
		m_display = XOpenDisplay(nullptr);
		assert(m_display);
		if (failInit)
			return false;
		m_window = XCreateSimpleWindow(m_display, DefaultRootWindow(m_display),
			0, 0, width, height, 0, 0, 0);
		assert(m_window);
		XMapWindow(m_display, m_window);
		XSync(m_display, False);
		return true;
	}

	EGLNativeDisplayType getNativeDisplay() override
	{
		return static_cast<EGLNativeDisplayType>(m_display);
	}

	EGLNativeWindowType getNativeWindow() override
	{
		return static_cast<EGLNativeWindowType>(m_window);
	}

	bool suspend() override
	{
		++suspendCalls;
		assert(eglGetCurrentContext() == EGL_NO_CONTEXT);
		if (failSuspend) {
			failSuspend = false;
			return false;
		}
		if (m_window)
			XDestroyWindow(m_display, m_window);
		m_window = 0;
		if (m_display)
			XCloseDisplay(m_display);
		m_display = nullptr;
		return true;
	}

	void checkColor(bool red)
	{
		assert(m_display && m_window);
		XSync(m_display, False);
		XWindowAttributes attributes;
		assert(XGetWindowAttributes(m_display, m_window, &attributes));
		XImage *image = XGetImage(m_display, m_window, 0, 0, 16, 16, AllPlanes, ZPixmap);
		assert(image);
		const unsigned long pixel = XGetPixel(image, 1, 1);
		assert((pixel & attributes.visual->red_mask) == (red ? attributes.visual->red_mask : 0));
		assert((pixel & attributes.visual->green_mask) == 0);
		assert((pixel & attributes.visual->blue_mask) == (red ? 0 : attributes.visual->blue_mask));
		XDestroyImage(image);
	}
};
}

void testEglNative(gRC &rc)
{
	uint8_t pixel = 0;
	gRGB palette[] = {gRGB(255, 0, 0, 0), gRGB(0, 0, 255, 0)};
	gUnmanagedSurface surface(1, 1, 8);
	surface.data = &pixel;
	surface.clut.data = palette;
	surface.clut.colors = 2;
	gEGLPresenter presenter;
	X11TestWindow window;

	rc.invoke([&]() {
		gEGLContext foreign;
		assert(foreign.initPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(!presenter.startWindow(window, 16, 16));
		assert(window.initCalls == 0);
		assert(foreign.close());
		window.failInit = true;
		window.failSuspend = true;
		assert(!presenter.startWindow(window, 16, 16));
		assert(window.initCalls == 1 && window.suspendCalls == 1);
		assert(!presenter.startPbuffer(EGL_DEFAULT_DISPLAY, 16, 16));
		assert(!presenter.startWindow(window, 16, 16));
	});
	assert(!presenter.stop());

	rc.invoke([&]() {
		assert(presenter.stop() && window.suspendCalls == 2);
		window.failInit = false;
		assert(presenter.startWindow(window, 16, 16));
		assert(presenter.present(surface));
		window.checkColor(true);
		pixel = 1;
		assert(presenter.present(surface));
		window.checkColor(false);

		window.failSuspend = true;
		assert(!presenter.stop());
		assert(eglGetCurrentContext() == EGL_NO_CONTEXT && gles::version == 0);
		assert(!presenter.present(surface));
		assert(!presenter.startWindow(window, 16, 16));
		assert(presenter.stop());
		assert(presenter.startWindow(window, 16, 16));
		assert(presenter.present(surface));
		window.checkColor(false);
		assert(presenter.stop());
		assert(window.initCalls == 3 && window.suspendCalls == 5);
	});
}
