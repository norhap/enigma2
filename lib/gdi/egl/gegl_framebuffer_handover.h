#pragma once

#include <functional>
#include <thread>

class gEGLDC;

// Experimental protocol; callers must serialize all framebuffer users and
// prevent concurrent drawing submissions across the transition.
class gEGLFramebufferHandover
{
public:
	enum class AcquireResult { acquired, busy, error };

private:
	enum class State { idle, waiting, acquired, failed };

	gEGLDC &m_dc;
	std::function<AcquireResult()> m_acquire;
	std::function<bool()> m_release;
	std::function<bool()> m_restart;
	const std::thread::id m_owner;
	State m_state = State::idle;

public:
	// Construct and call on the render thread. The DC, callbacks and captures
	// must outlive this object; callbacks must be serialized and not throw.
	// Busy means the lock was not acquired; error means ownership is uncertain.
	// Release must report success only after ownership and restoration are complete.
	gEGLFramebufferHandover(gEGLDC &dc, std::function<AcquireResult()> acquire,
		std::function<bool()> release, std::function<bool()> restart);
	gEGLFramebufferHandover(const gEGLFramebufferHandover &) = delete;
	gEGLFramebufferHandover &operator=(const gEGLFramebufferHandover &) = delete;

	AcquireResult acquire();
	// Success permits the caller to request a full redraw on the GUI thread.
	// A failure is terminal: do not retry an uncertain release or restart.
	bool releaseAndRestart();
};
