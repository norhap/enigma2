#include <lib/base/eerror.h>
#include <lib/gdi/egl/gegl_trial_channel.h>
#include <lib/gdi/grc.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
bool parseTrialDescriptor(const char *text, int &fd)
{
	if (!text || !*text)
		return false;
	int value = 0;
	for (const char *p = text; *p; ++p) {
		if (*p < '0' || *p > '9' || value > (std::numeric_limits<int>::max() - (*p - '0')) / 10)
			return false;
		value = value * 10 + (*p - '0');
	}
	fd = value;
	return true;
}

bool sendTrialEvent(int socketFd, unsigned char event)
{
	const ssize_t sent = send(socketFd, &event, sizeof(event), MSG_DONTWAIT | MSG_NOSIGNAL);
	if (sent == 1)
		return true;
	if (sent < 0)
		eWarning("[EGL trial] readiness channel send failed: %s", std::strerror(errno));
	else
		eWarning("[EGL trial] readiness channel sent no event");
	return false;
}
}

bool sendEGLTrialReadiness(int socketFd, bool ready)
{
	return sendTrialEvent(socketFd, ready ? 0x01 : 0x00);
}

gEGLTrialProgressProbe::gEGLTrialProgressProbe(gRC &rc)
	: m_rc(rc), m_completed(std::make_shared<std::atomic<bool>>(false))
{
}

gEGLTrialProgressProbe::Outcome gEGLTrialProgressProbe::poll()
{
	if (m_pending) {
		if (!m_completed->load())
			return Outcome::pending;
		m_pending = false;
		return Outcome::progressed;
	}
	m_completed->store(false);
	const auto completed = m_completed;
	if (!m_rc.tryInvokeAsync([completed]() { completed->store(true); }))
		return Outcome::queueBusy;
	m_pending = true;
	return Outcome::pending;
}

bool gEGLTrialStopMonitor::start(int timeoutMs)
{
	if (timeoutMs <= 0 || m_status.load() != Outcome::idle) {
		eWarning("[EGL trial] invalid or already started stop monitor");
		return false;
	}
	m_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	m_status.store(Outcome::pending);
	return true;
}

bool gEGLTrialStopMonitor::complete(bool success)
{
	Outcome expected = Outcome::pending;
	if (m_status.load() != Outcome::pending)
		return false;
	const Outcome result = std::chrono::steady_clock::now() >= m_deadline ? Outcome::timedOut :
		success ? Outcome::succeeded : Outcome::failed;
	return m_status.compare_exchange_strong(expected, result) && result != Outcome::timedOut;
}

gEGLTrialStopMonitor::Outcome gEGLTrialStopMonitor::status()
{
	Outcome current = m_status.load();
	if (current == Outcome::pending && std::chrono::steady_clock::now() >= m_deadline) {
		if (m_status.compare_exchange_strong(current, Outcome::timedOut))
			return Outcome::timedOut;
	}
	return current;
}

gEGLTrialStopSignal::~gEGLTrialStopSignal()
{
	if (m_fd >= 0 && ::close(m_fd) < 0)
		eWarning("[EGL trial] cannot close stop signal: %s", std::strerror(errno));
}

bool gEGLTrialStopSignal::init()
{
	if (m_fd >= 0) {
		eWarning("[EGL trial] stop signal already initialized");
		return false;
	}
	m_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	if (m_fd < 0) {
		eWarning("[EGL trial] cannot create stop signal: %s", std::strerror(errno));
		return false;
	}
	return true;
}

bool gEGLTrialStopSignal::tryRequest()
{
	if (m_fd < 0) {
		errno = EBADF;
		return false;
	}
	if (eventfd_write(m_fd, 1) == 0 || errno == EAGAIN)
		return true;
	return false;
}

bool gEGLTrialStopSignal::request()
{
	if (tryRequest())
		return true;
	eWarning("[EGL trial] cannot request stop: %s", std::strerror(errno));
	return false;
}

void gEGLTrialStopSignal::requestOrExit()
{
	if (!tryRequest())
		_exit(125);
}

bool gEGLTrialStopSignal::consume()
{
	if (m_fd < 0) {
		eWarning("[EGL trial] stop signal is not initialized");
		return false;
	}
	eventfd_t count = 0;
	if (eventfd_read(m_fd, &count) == 0)
		return true;
	eWarning("[EGL trial] cannot consume stop signal: %s", std::strerror(errno));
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

bool gEGLTrialChannel::adoptFromEnvironment()
{
	int socketFd = -1;
	int ackFd = -1;
	if (!parseTrialDescriptor(std::getenv("E2EGL_CONFIRM_FD"), socketFd) ||
		!parseTrialDescriptor(std::getenv("E2EGL_ACK_FD"), ackFd)) {
		eWarning("[EGL trial] missing or invalid descriptor environment");
		return false;
	}
	return adopt(socketFd, ackFd);
}

bool gEGLTrialChannel::notify(bool ready)
{
	return notifyEvent(ready ? 0x01 : 0x00);
}

gEGLTrialChannel::Acknowledgment gEGLTrialChannel::checkAcknowledgment()
{
	if (m_ack < 0) {
		eWarning("[EGL trial] acknowledgement channel is not active");
		return Acknowledgment::failed;
	}
	pollfd descriptor = {m_ack, POLLIN, 0};
	const int result = poll(&descriptor, 1, 0);
	if (result < 0 && errno == EINTR)
		return Acknowledgment::pending;
	if (result < 0 || descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) {
		eWarning("[EGL trial] acknowledgement channel failed or closed");
		close();
		return Acknowledgment::failed;
	}
	if (!result)
		return m_acknowledged ? Acknowledgment::acknowledged : Acknowledgment::pending;
	if (!(descriptor.revents & POLLIN) || m_acknowledged) {
		eWarning("[EGL trial] unexpected acknowledgement channel event");
		close();
		return Acknowledgment::failed;
	}
	unsigned char event = 0;
	const ssize_t received = ::read(m_ack, &event, sizeof(event));
	if (received < 0 && errno == EINTR)
		return Acknowledgment::pending;
	if (received != 1 || event != 0x06) {
		eWarning("[EGL trial] invalid acknowledgement");
		close();
		return Acknowledgment::failed;
	}
	m_acknowledged = true;
	return Acknowledgment::acknowledged;
}

bool gEGLTrialChannel::notifyFatal()
{
	return notifyEvent(0x02);
}

gEGLTrialChannel::Approval gEGLTrialChannel::checkApproval()
{
	if (m_socket < 0 || !m_acknowledged) {
		eWarning("[EGL trial] approval requires acknowledged readiness");
		return Approval::failed;
	}
	if (m_approved)
		return Approval::approved;
	unsigned char event = 0;
	const ssize_t received = recv(m_socket, &event, sizeof(event), MSG_DONTWAIT);
	if (received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
		return Approval::pending;
	if (received != 1 || event != 0x05) {
		eWarning("[EGL trial] approval channel closed or sent an invalid event");
		close();
		return Approval::failed;
	}
	m_approved = true;
	return Approval::approved;
}

bool gEGLTrialChannel::notifyHeartbeat()
{
	if (!m_acknowledged) {
		eWarning("[EGL trial] heartbeat requires acknowledged readiness");
		return false;
	}
	return notifyEvent(0x04);
}

bool gEGLTrialChannel::finish()
{
	const bool sent = notifyEvent(0x03);
	close();
	return sent;
}

bool gEGLTrialChannel::notifyEvent(unsigned char event)
{
	if (m_socket < 0) {
		eWarning("[EGL trial] readiness channel is not active");
		return false;
	}
	if (sendTrialEvent(m_socket, event))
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
	m_acknowledged = false;
	m_approved = false;
}

gEGLTrialNotifier::gEGLTrialNotifier(gEGLTrialChannel &channel, gEGLTrialStopSignal &stopSignal)
	: m_channel(channel), m_stopSignal(stopSignal)
{
}

void gEGLTrialNotifier::notifyReadiness(bool ready)
{
	if (!m_channel.notify(ready)) {
		m_notificationFailed.store(true);
		m_stopSignal.requestOrExit();
	}
}

void gEGLTrialNotifier::notifyFatal()
{
	if (!m_channel.notifyFatal())
		m_notificationFailed.store(true);
	m_stopSignal.requestOrExit();
}
