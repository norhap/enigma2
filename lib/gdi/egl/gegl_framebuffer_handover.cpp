#include <lib/base/eerror.h>
#include <lib/gdi/egl/gegl_dc.h>
#include <lib/gdi/egl/gegl_framebuffer_handover.h>

#include <utility>

gEGLFramebufferHandover::gEGLFramebufferHandover(gEGLDC &dc,
	std::function<AcquireResult()> acquire, std::function<bool()> release,
	std::function<bool()> restart)
	: m_dc(dc), m_acquire(std::move(acquire)), m_release(std::move(release)),
	  m_restart(std::move(restart)), m_owner(std::this_thread::get_id())
{
}

gEGLFramebufferHandover::AcquireResult gEGLFramebufferHandover::acquire()
{
	if (m_owner != std::this_thread::get_id()) {
		eWarning("[gEGLFramebufferHandover] acquire called outside the render thread");
		return AcquireResult::error;
	}
	if ((m_state != State::idle && m_state != State::waiting) ||
		!m_acquire || !m_release || !m_restart) {
		eWarning("[gEGLFramebufferHandover] cannot acquire in the current state");
		return AcquireResult::error;
	}
	if (m_state == State::idle) {
		m_state = State::failed;
		if (!m_dc.stopForFramebuffer()) {
			eWarning("[gEGLFramebufferHandover] native display release was not confirmed");
			return AcquireResult::error;
		}
		m_state = State::waiting;
	}
	const AcquireResult result = m_acquire();
	switch (result) {
	case AcquireResult::acquired:
		m_state = State::acquired;
		break;
	case AcquireResult::busy:
		break;
	case AcquireResult::error:
		eWarning("[gEGLFramebufferHandover] framebuffer acquisition failed");
		m_state = State::failed;
		break;
	}
	return result;
}

bool gEGLFramebufferHandover::releaseAndRestart()
{
	if (m_owner != std::this_thread::get_id()) {
		eWarning("[gEGLFramebufferHandover] release called outside the render thread");
		return false;
	}
	if (m_state != State::acquired) {
		eWarning("[gEGLFramebufferHandover] framebuffer is not owned");
		return false;
	}
	m_state = State::failed;
	if (!m_release()) {
		eWarning("[gEGLFramebufferHandover] framebuffer release or restoration failed");
		return false;
	}
	if (!m_dc.finishFramebufferHandover() || !m_restart()) {
		eWarning("[gEGLFramebufferHandover] output restart failed");
		return false;
	}
	m_state = State::idle;
	return true;
}
