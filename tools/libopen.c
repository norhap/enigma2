#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>

#undef DEBUG

/* Avoid dlopen here: allocation tracers can re-enter their loader hooks. */
static void *resolve_next_function(const char *name)
{
	dlerror();
	void *function = dlsym(RTLD_NEXT, name);
	const char *error = dlerror();
	if (error || !function)
	{
		fprintf(stderr, "libopen: cannot resolve %s: %s\n", name, error ? error : "null function");
		exit(1);
	}
	return function;
}

int open64(const char *pathname, int flags, ...)
{
	typedef int (*FUNC_PTR) (const char* pathname, int flags, ...);
	static FUNC_PTR libc_open64;
	int fd=-1;
	int mode = 0;	
	int needs_mode;
	va_list ap;
	if (!libc_open64)
	{
		libc_open64 = (FUNC_PTR) resolve_next_function("open64");
	}
	needs_mode = flags & O_CREAT;
#ifdef O_TMPFILE
	if ((flags & O_TMPFILE) == O_TMPFILE)
		needs_mode = 1;
#endif
	if (needs_mode)
	{
		va_start(ap, flags);
		mode = va_arg(ap, int);
		va_end(ap);
	}
	fd = libc_open64(pathname, flags, mode);
	if (fd >= 0)
	{
		int fd_flags = fcntl(fd, F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(fd, F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "open64 %s, flags %d, mode %04o returned fd %d\n", pathname, flags, (unsigned int)mode, fd);
#endif
	}
	return fd;
}

#if _FILE_OFFSET_BITS != 64
int open(const char *pathname, int flags, ...)
{
	typedef int (*FUNC_PTR) (const char* pathname, int flags, ...);
	static FUNC_PTR libc_open;
	int fd=-1;
	int mode = 0;
	int needs_mode;
	va_list ap;
	if (!libc_open)
	{
		libc_open = (FUNC_PTR) resolve_next_function("open");
	}
	needs_mode = flags & O_CREAT;
#ifdef O_TMPFILE
	if ((flags & O_TMPFILE) == O_TMPFILE)
		needs_mode = 1;
#endif
	if (needs_mode)
	{
		va_start(ap, flags);
		mode = va_arg(ap, int);
		va_end(ap);
	}
	fd = libc_open(pathname, flags, mode);
	if (fd >= 0)
	{
		int fd_flags = fcntl(fd, F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(fd, F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "open %s, flags %d, mode %04o returned fd %d\n", pathname, flags, (unsigned int)mode, fd);
#endif
	}
	return fd;
}
#endif

FILE *fopen64(const char *pathname, const char *mode)
{
	typedef FILE *(*FUNC_PTR) (const char* pathname, const char *mode);
	static FUNC_PTR libc_fopen64;
	FILE *f=0;
	if (!libc_fopen64)
	{
		libc_fopen64 = (FUNC_PTR) resolve_next_function("fopen64");
	}
	f = libc_fopen64(pathname, mode);
	if (f)
	{
		int fd = fileno(f);
		int fd_flags = fcntl(fd, F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(fd, F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "fopen64 %s, mode %s returned FILE* %p fd %d\n", pathname, mode, f, fd);
#endif
	}
	return f;
}

#if _FILE_OFFSET_BITS != 64
FILE *fopen(const char *pathname, const char *mode)
{
	typedef FILE *(*FUNC_PTR) (const char* pathname, const char *mode);
	static FUNC_PTR libc_fopen;
	FILE *f=0;
	if (!libc_fopen)
	{
		libc_fopen = (FUNC_PTR) resolve_next_function("fopen");
	}
	f = libc_fopen(pathname, mode);
	if (f)
	{
		int fd = fileno(f);
		int fd_flags = fcntl(fd, F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(fd, F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "fopen %s, mode %s returned FILE* %p fd %d\n", pathname, mode, f, fd);
#endif
	}
	return f;
}
#endif

int socket(int domain, int type, int protocol)
{
	typedef int (*FUNC_PTR) (int domain, int type, int protocol);
	static FUNC_PTR libc_socket;
	int fd=-1;
	if (!libc_socket)
	{
		libc_socket = (FUNC_PTR) resolve_next_function("socket");
	}
	fd = libc_socket(domain, type, protocol);
	if (fd >= 0)
	{
		int fd_flags = fcntl(fd, F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(fd, F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "socket fd %d\n", fd);
#endif
	}
	return fd;
}

int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
	typedef int (*FUNC_PTR) (int sockfd, struct sockaddr *addr, socklen_t *addrlen);
	static FUNC_PTR libc_accept;
	int fd;

	if (!libc_accept)
	{
		libc_accept = (FUNC_PTR) resolve_next_function("accept");
	}
	fd = libc_accept(sockfd, addr, addrlen);
	if (fd >= 0)
	{
		int fd_flags = fcntl(fd, F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(fd, F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "accept fd %d\n", fd);
#endif
	}
	return fd;
}

int socketpair(int d, int type, int protocol, int sv[2])
{
	typedef int (*FUNC_PTR) (int d, int type, int protocol, int sv[2]);
	static FUNC_PTR libc_socketpair;
	int ret=-1;
	if (!libc_socketpair)
	{
		libc_socketpair = (FUNC_PTR) resolve_next_function("socketpair");
	}
	ret = libc_socketpair(d, type, protocol, sv);
	if (!ret)
	{
		int fd_flags = fcntl(sv[0], F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(sv[0], F_SETFD, fd_flags);
		}
		fd_flags = fcntl(sv[1], F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(sv[1], F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "socketpair fd %d %d\n", sv[0], sv[1]);
#endif
	}
	return ret;
}

int pipe(int modus[2])
{
	typedef int (*FUNC_PTR) (int modus[2]);
	static FUNC_PTR libc_pipe;
	int ret=-1;
	if (!libc_pipe)
	{
		libc_pipe = (FUNC_PTR) resolve_next_function("pipe");
	}
	ret = libc_pipe(modus);
	if (!ret)
	{
		int fd_flags = fcntl(modus[0], F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(modus[0], F_SETFD, fd_flags);
		}
		fd_flags = fcntl(modus[1], F_GETFD, 0);
		if (fd_flags >= 0)
		{
			fd_flags |= FD_CLOEXEC;
			fcntl(modus[1], F_SETFD, fd_flags);
		}
#ifdef DEBUG
		fprintf(stdout, "pipe fds[%d, %d]\n", modus[0], modus[1]);
#endif
	}
	return ret;
}

