#include <lib/base/eerror.h>
#include <lib/gdi/egl/gegl_trial_channel.h>

#include <cerrno>
#include <cstring>
#include <sys/socket.h>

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
