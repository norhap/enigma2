#include <lib/base/eerror.h>
#include <lib/gdi/egl/gegl_trial_channel.h>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

bool sendEGLTrialReadiness(int socketFd, bool ready)
{
	const unsigned char event = ready ? 0x01 : 0x00;
	const ssize_t sent = send(socketFd, &event, sizeof(event), MSG_DONTWAIT | MSG_NOSIGNAL);
	if (sent == 1)
		return true;
	if (sent < 0)
		eWarning("[EGL trial] readiness channel send failed: %s", std::strerror(errno));
	else
		eWarning("[EGL trial] readiness channel sent no event");
	return false;
}

gEGLTrialChannel::~gEGLTrialChannel()
{
	close();
}

bool gEGLTrialChannel::adopt(int socketFd, int ackFd)
{
	if (m_socket >= 0 || m_ack >= 0 || socketFd < 3 || ackFd < 3 || socketFd == ackFd) {
		eWarning("[EGL trial] invalid or already adopted descriptors");
		return false;
	}
	int type = 0;
	socklen_t typeSize = sizeof(type);
	sockaddr_storage peer = {};
	socklen_t peerSize = sizeof(peer);
	struct stat ackStat = {};
	const int socketFlags = fcntl(socketFd, F_GETFD);
	const int ackFlags = fcntl(ackFd, F_GETFD);
	const int ackStatus = fcntl(ackFd, F_GETFL);
	if (socketFlags < 0 || ackFlags < 0 || ackStatus < 0 ||
		getsockopt(socketFd, SOL_SOCKET, SO_TYPE, &type, &typeSize) < 0 || type != SOCK_STREAM ||
		getpeername(socketFd, reinterpret_cast<sockaddr *>(&peer), &peerSize) < 0 || peer.ss_family != AF_UNIX ||
		fstat(ackFd, &ackStat) < 0 || !S_ISFIFO(ackStat.st_mode) || (ackStatus & O_ACCMODE) != O_RDONLY) {
		eWarning("[EGL trial] readiness socket or acknowledgement pipe is invalid");
		return false;
	}
	if (fcntl(socketFd, F_SETFD, socketFlags | FD_CLOEXEC) < 0 ||
		fcntl(ackFd, F_SETFD, ackFlags | FD_CLOEXEC) < 0) {
		eWarning("[EGL trial] cannot protect trial descriptors from exec: %s", std::strerror(errno));
		return false;
	}
	m_socket = socketFd;
	m_ack = ackFd;
	return true;
}

bool gEGLTrialChannel::notify(bool ready)
{
	if (m_socket < 0) {
		eWarning("[EGL trial] readiness channel is not active");
		return false;
	}
	if (sendEGLTrialReadiness(m_socket, ready))
		return true;
	close();
	return false;
}

void gEGLTrialChannel::close()
{
	if (m_socket >= 0 && ::close(m_socket) < 0)
		eWarning("[EGL trial] cannot close readiness socket: %s", std::strerror(errno));
	if (m_ack >= 0 && ::close(m_ack) < 0)
		eWarning("[EGL trial] cannot close acknowledgement pipe: %s", std::strerror(errno));
	m_socket = m_ack = -1;
}
