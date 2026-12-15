#pragma once

// The caller owns the socket, prevents inheritance across exec, and stops the trial on failure.
bool sendEGLTrialReadiness(int socketFd, bool ready);

// Configure before enabling the observer; calls and destruction must be
// serialized. A failed notification closes both descriptors but the caller
// must still stop the trial.
class gEGLTrialChannel
{
	int m_socket = -1;
	int m_ack = -1;

public:
	gEGLTrialChannel() = default;
	~gEGLTrialChannel();
	gEGLTrialChannel(const gEGLTrialChannel &) = delete;
	gEGLTrialChannel &operator=(const gEGLTrialChannel &) = delete;

	// On success takes ownership of a connected local stream socket and the
	// read end of an acknowledgement pipe. On failure ownership stays with caller.
	bool adopt(int socketFd, int ackFd);
	bool adoptFromEnvironment();
	bool notify(bool ready);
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
