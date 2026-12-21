#pragma once

#include <atomic>
#include <chrono>
#include <memory>

class gRC;

// The caller owns the socket, prevents inheritance across exec, and stops the trial on failure.
bool sendEGLTrialReadiness(int socketFd, bool ready);

// Poll from one thread only. The render controller must remain alive while
// polling; a queued callback retains its own state if this probe is destroyed.
class gEGLTrialProgressProbe
{
public:
	enum class Outcome { queueBusy, pending, progressed };

private:
	gRC &m_rc;
	std::shared_ptr<std::atomic<bool>> m_completed;
	bool m_pending = false;

public:
	explicit gEGLTrialProgressProbe(gRC &rc);
	gEGLTrialProgressProbe(const gEGLTrialProgressProbe &) = delete;
	gEGLTrialProgressProbe &operator=(const gEGLTrialProgressProbe &) = delete;
	// Nonblocking; progressed is reported once per completed render callback.
	Outcome poll();
};

// One-shot completion tracking. Start on the main thread before enqueueing;
// keep this object and all callback captures alive until the render callback
// has drained, including after a timeout.
class gEGLTrialStopMonitor
{
public:
	enum class Outcome { idle, pending, succeeded, failed, timedOut };

private:
	std::atomic<Outcome> m_status{Outcome::idle};
	std::chrono::steady_clock::time_point m_deadline;

public:
	bool start(int timeoutMs);
	// Render thread: false means the result was late or already recorded.
	bool complete(bool success);
	// Main thread: enforces the deadline, but does not stop or terminate anything.
	Outcome status();
};

// Create before attaching the render observer. Keep the signal and its
// notifier alive until all producer callbacks have drained; destroy the
// notifier before this object. Requests coalesce and do not stop the trial.
class gEGLTrialStopSignal
{
	int m_fd = -1;
	bool tryRequest();

public:
	gEGLTrialStopSignal() = default;
	~gEGLTrialStopSignal();
	gEGLTrialStopSignal(const gEGLTrialStopSignal &) = delete;
	gEGLTrialStopSignal &operator=(const gEGLTrialStopSignal &) = delete;

	bool init();
	// Nonblocking. A failure requires an independent fail-safe from the caller.
	bool request();
	// Experimental trial only: on failure, immediately exit the process with
	// status 125 without running cleanup. The caller must not rely on logging.
	void requestOrExit();
	// Call on the main loop thread when the descriptor becomes readable.
	bool consume();
	int fd() const { return m_fd; }
};

// Configure before enabling the observer; calls and destruction must be
// serialized. A failed notification closes both descriptors but the caller
// must still stop the trial.
class gEGLTrialChannel
{
	int m_socket = -1;
	int m_ack = -1;
	bool m_acknowledged = false;
	bool m_approved = false;

public:
	enum class Acknowledgment { pending, acknowledged, failed };
	enum class Approval { pending, approved, failed };

	gEGLTrialChannel() = default;
	~gEGLTrialChannel();
	gEGLTrialChannel(const gEGLTrialChannel &) = delete;
	gEGLTrialChannel &operator=(const gEGLTrialChannel &) = delete;

	// On success takes ownership of a connected local stream socket and the
	// read end of an acknowledgement pipe. On failure ownership stays with caller.
	bool adopt(int socketFd, int ackFd);
	bool adoptFromEnvironment();
	bool notify(bool ready);
	// Nonblocking. Acknowledgment means receipt of readiness, not operator
	// approval. The caller must stop the trial on failure and keep checking.
	Acknowledgment checkAcknowledgment();
	// Only with supervisor --notify-approval and after readiness acknowledgement.
	// Serialize with notifications, acknowledgement checks and close.
	Approval checkApproval();
	// Only with an explicitly enabled supervisor watchdog, after acknowledgement.
	// Like other channel calls, this must be serialized with observers and close.
	bool notifyHeartbeat();
	// Report a fatal trial error even after approval. The caller must stop the
	// trial regardless of whether the event could be sent.
	bool notifyFatal();
	// Call only after the trial has stopped normally; always closes the channel.
	bool finish();
	int acknowledgmentFd() const { return m_ack; }
	void close();

private:
	bool notifyEvent(unsigned char event);
};

// Keep the channel, signal and notifier alive until all observer callbacks
// have drained. Serialize channel access with acknowledgement and shutdown.
class gEGLTrialNotifier
{
	gEGLTrialChannel &m_channel;
	gEGLTrialStopSignal &m_stopSignal;
	std::atomic<bool> m_notificationFailed{false};

public:
	gEGLTrialNotifier(gEGLTrialChannel &channel, gEGLTrialStopSignal &stopSignal);
	gEGLTrialNotifier(const gEGLTrialNotifier &) = delete;
	gEGLTrialNotifier &operator=(const gEGLTrialNotifier &) = delete;
	// Render thread; a failed notification requests a local fail-safe stop.
	void notifyReadiness(bool ready);
	// Render thread; always requests a local stop, even if notification fails.
	void notifyFatal();
	bool notificationFailed() const { return m_notificationFailed.load(); }
};
