#include <lib/gdi/fb.h>

#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(NDEBUG) || defined(CONFIG_ION)
#error "This diagnostic requires assertions and a non-ION host build"
#endif

#ifndef FBIO_SET_MANUAL_BLIT
#define FBIO_SET_MANUAL_BLIT _IOW('F', 0x21, __u8)
#endif
#ifndef FBIO_BLIT
#define FBIO_BLIT 0x22
#endif

namespace
{
const int fakeFd = 12345;
const char *const fakeDevice = "/dev/isolated-test-framebuffer";
unsigned char framebufferMemory[4096];
fb_var_screeninfo mode = {};
bool failMode = false;
bool failPalette = false;
int paletteError = EIO;
bool failManualDisable = false;
bool failManualEnable = false;
bool failFixedInfo = false;
bool failOpen = false;
#ifdef ENABLE_GLES_SHADERS
bool failBlit = false;
#endif
int fixedInfoFailures = 0;
#ifdef ENABLE_GLES_SHADERS
bool failGetMode = false;
bool mismatchMode = false;
int getModeFailures = 0;
#endif
int modeFailures = 0;
int paletteFailures = 0;
int manualFailures = 0;
int paletteCalls = 0;
int modeCalls = 0;
}

int debugLvl = 5;
void eDebugImpl(int, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	std::vfprintf(stderr, format, args);
	std::fputc('\n', stderr);
	va_end(args);
}

extern "C" int __wrap_open(const char *path, int, ...)
{
	if (!std::strcmp(path, fakeDevice)) {
		if (failOpen) {
			errno = ENOENT;
			return -1;
		}
		return fakeFd;
	}
	assert(!std::strcmp(path, "/dev/tty0"));
	errno = ENOENT;
	return -1;
}

extern "C" int __wrap_open64(const char *path, int flags, ...)
{
	return __wrap_open(path, flags);
}

extern "C" int __wrap_close(int fd)
{
	assert(fd == fakeFd);
	return 0;
}

extern "C" void *__wrap_mmap(void *, size_t length, int, int, int fd, off_t)
{
	assert(fd == fakeFd && length <= sizeof(framebufferMemory));
	return framebufferMemory;
}

extern "C" void *__wrap_mmap64(void *address, size_t length, int protection,
	int flags, int fd, off64_t offset)
{
	assert(offset == 0);
	return __wrap_mmap(address, length, protection, flags, fd, 0);
}

extern "C" int __wrap_msync(void *address, size_t length, int)
{
	assert(address == framebufferMemory && length <= sizeof(framebufferMemory));
	return 0;
}

extern "C" int __wrap_munmap(void *address, size_t length)
{
	assert(address == framebufferMemory && length <= sizeof(framebufferMemory));
	return 0;
}

extern "C" int __wrap_ioctl(int fd, unsigned long request, ...)
{
	if (fd == -1 && request == FBIO_SET_MANUAL_BLIT) {
		errno = EBADF;
		return -1;
	}
	assert(fd == fakeFd);
	if (request == FBIO_BLIT) {
#ifdef ENABLE_GLES_SHADERS
		if (failBlit) {
			errno = EIO;
			return -1;
		}
#endif
		return 0;
	}

	if (request == FBIOGET_VSCREENINFO) {
		va_list args;
		va_start(args, request);
		fb_var_screeninfo *screen = va_arg(args, fb_var_screeninfo *);
		va_end(args);
		assert(screen);
#ifdef ENABLE_GLES_SHADERS
		if (failGetMode) {
			++getModeFailures;
			errno = EIO;
			return -1;
		}
#endif
		*screen = mode;
#ifdef ENABLE_GLES_SHADERS
		if (mismatchMode)
			++screen->xres;
#endif
		return 0;
	}
	if (request == FBIOGET_FSCREENINFO) {
		va_list args;
		va_start(args, request);
		fb_fix_screeninfo *fix = va_arg(args, fb_fix_screeninfo *);
		va_end(args);
		assert(fix);
		if (failFixedInfo) {
			++fixedInfoFailures;
			errno = EIO;
			return -1;
		}
		std::memset(fix, 0, sizeof(*fix));
		fix->smem_len = sizeof(framebufferMemory);
		fix->line_length = 16;
		return 0;
	}
	if (request == FBIOPUT_VSCREENINFO) {
		va_list args;
		va_start(args, request);
		fb_var_screeninfo *screen = va_arg(args, fb_var_screeninfo *);
		va_end(args);
		assert(screen);
		++modeCalls;
		if (failMode) {
			++modeFailures;
			errno = EIO;
			return -1;
		}
		mode = *screen;
		return 0;
	}
	if (request == FBIOPUTCMAP) {
		++paletteCalls;
		if (failPalette) {
			++paletteFailures;
			errno = paletteError;
			return -1;
		}
		return 0;
	}
	if (request == FBIO_SET_MANUAL_BLIT) {
		va_list args;
		va_start(args, request);
		unsigned char *enabled = va_arg(args, unsigned char *);
		va_end(args);
		assert(enabled);
		if ((failManualDisable && !*enabled) || (failManualEnable && *enabled)) {
			++manualFailures;
			errno = EIO;
			return -1;
		}
		return 0;
	}
	std::fprintf(stderr, "Unexpected ioctl: %lu\n", request);
	std::abort();
}

int main()
{
	mode.xres = mode.yres = mode.xres_virtual = mode.yres_virtual = 4;
	mode.bits_per_pixel = 32;
	{
		failOpen = true;
		fbClass framebuffer(fakeDevice);
		failOpen = false;
		assert(framebuffer.lock() == -1 && !framebuffer.islocked());
		assert(framebuffer.lock() == -1 && !framebuffer.islocked());
	}
	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.Available() == static_cast<int>(sizeof(framebufferMemory)));
		assert(framebuffer.SetMode(4, 4, 32) == 0);
#ifdef ENABLE_GLES_SHADERS
		assert(framebuffer.supportsEGLFallback32());
#endif

		assert(framebuffer.lock() == fakeFd);
		assert(framebuffer.islocked() && framebuffer.lock() == -1);
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.supportsEGLFallback32());
#endif
		const int initialModeCalls = modeCalls;
		const int initialPaletteCalls = paletteCalls;
#ifdef ENABLE_GLES_SHADERS
		assert(framebuffer.unlockForEGL());
		assert(!framebuffer.unlockForEGL());
#else
		framebuffer.unlock();
#endif
		assert(!framebuffer.islocked());
		assert(modeCalls == initialModeCalls + 1 && paletteCalls == initialPaletteCalls + 1);
#ifdef ENABLE_GLES_SHADERS
		assert(framebuffer.supportsEGLFallback32());
#endif

		failManualDisable = true;
		assert(framebuffer.lock() == fakeFd);
		assert(manualFailures == 1 && framebuffer.islocked());
		failManualDisable = false;
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.unlockForEGL());
#else
		framebuffer.unlock();
#endif
		assert(!framebuffer.islocked());
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.supportsEGLFallback32());
		assert(framebuffer.lock() == fakeFd);
		framebuffer.unlock();
		assert(!framebuffer.supportsEGLFallback32());
#endif
	}

	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
#ifdef ENABLE_GLES_SHADERS
		assert(framebuffer.supportsEGLFallback32());
#endif
		assert(framebuffer.lock() == fakeFd);
		failManualEnable = true;
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.unlockForEGL());
#else
		framebuffer.unlock();
#endif
		failManualEnable = false;
		assert(manualFailures == 2 && !framebuffer.islocked());
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.supportsEGLFallback32());
#endif
	}

	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
#ifdef ENABLE_GLES_SHADERS
		assert(framebuffer.supportsEGLFallback32());
#endif
		assert(framebuffer.lock() == fakeFd);
		failMode = true;
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.unlockForEGL());
#else
		framebuffer.unlock();
#endif
		failMode = false;
		assert(modeFailures == 2);
		assert(!framebuffer.islocked());
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.supportsEGLFallback32());
#endif
	}

	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
#ifdef ENABLE_GLES_SHADERS
		assert(framebuffer.supportsEGLFallback32());
#endif
		assert(framebuffer.lock() == fakeFd);
		failPalette = true;
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.unlockForEGL());
#else
		framebuffer.unlock();
#endif
		failPalette = false;
		assert(paletteFailures == 1);
		assert(!framebuffer.islocked());
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.supportsEGLFallback32());
#endif
	}
	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
		std::memset(framebufferMemory, 0x5a, sizeof(framebufferMemory));
		failFixedInfo = true;
		assert(framebuffer.SetMode(4, 4, 32) == fbClass::fixedInfoFailure);
		failFixedInfo = false;
		assert(fixedInfoFailures == 1);
		for (unsigned char value : framebufferMemory)
			assert(value == 0x5a);
#ifdef ENABLE_GLES_SHADERS
		assert(!framebuffer.supportsEGLFallback32());
#endif
	}

	const pid_t child = fork();
	assert(child >= 0);
	if (!child) {
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
		assert(framebuffer.lock() == fakeFd);
		failFixedInfo = true;
		framebuffer.unlock();
		::_exit(99);
	}
	int status = 0;
	assert(waitpid(child, &status, 0) == child);
	assert(WIFEXITED(status) && WEXITSTATUS(status) == EXIT_FAILURE);
	std::fprintf(stderr, "[fb test] fixed-info failure returns safely and stops unlock\n");
#ifdef ENABLE_GLES_SHADERS
	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
		assert(framebuffer.lock() == fakeFd);
		failPalette = true;
		paletteError = EINVAL;
		assert(framebuffer.unlockForEGL());
		assert(!framebuffer.islocked() && !framebuffer.supportsEGLFallback32());

		assert(framebuffer.lock() == fakeFd);
		paletteError = EIO;
		assert(!framebuffer.unlockForEGL());
		assert(framebuffer.lock() == fakeFd);
		paletteError = EINVAL;
		assert(!framebuffer.unlockForEGL());
		failPalette = false;
		paletteError = EIO;
	}
	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 16) == 0);
		assert(framebuffer.lock() == fakeFd);
		failPalette = true;
		paletteError = EINVAL;
		assert(!framebuffer.unlockForEGL());
		failPalette = false;
		paletteError = EIO;
	}
	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
		assert(framebuffer.supportsEGLFallback32());
		assert(framebuffer.lock() == fakeFd);
		failGetMode = true;
		assert(!framebuffer.unlockForEGL());
		failGetMode = false;
		assert(getModeFailures == 1 && !framebuffer.islocked());
		assert(!framebuffer.supportsEGLFallback32());
	}

	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
		assert(framebuffer.supportsEGLFallback32());
		assert(framebuffer.lock() == fakeFd);
		mismatchMode = true;
		assert(!framebuffer.unlockForEGL());
		mismatchMode = false;
		assert(!framebuffer.islocked());
		assert(!framebuffer.supportsEGLFallback32());
	}
	{
		fbClass framebuffer(fakeDevice);
		assert(framebuffer.SetMode(4, 4, 32) == 0);
		assert(framebuffer.supportsEGLFallback32());
		assert(framebuffer.lock() == fakeFd);
		failBlit = true;
		assert(!framebuffer.unlockForEGL());
		failBlit = false;
		assert(!framebuffer.islocked() && !framebuffer.supportsEGLFallback32());
	}
	{
		alignas(fbClass) unsigned char storage[sizeof(fbClass)];
		fbClass *framebuffer = new (storage) fbClass(fakeDevice);
		assert(framebuffer->SetMode(4, 4, 32) == 0);
		assert(framebuffer->lock() == fakeFd);
		failPalette = true;
		assert(!framebuffer->unlockForEGL());
		failPalette = false;
		assert(!framebuffer->supportsEGLFallback32());
		framebuffer->~fbClass();

		framebuffer = new (storage) fbClass(fakeDevice);
		assert(framebuffer->SetMode(4, 4, 32) == 0);
		assert(framebuffer->supportsEGLFallback32());
		assert(framebuffer->lock() == fakeFd);
		assert(framebuffer->unlockForEGL());
		framebuffer->~fbClass();
	}
	std::fprintf(stderr, "[fb test] unconfirmed framebuffer modes disable EGL fallback\n");
#endif
#ifdef ENABLE_GLES_SHADERS
	std::fprintf(stderr, "[fb test] detected failures disable EGL framebuffer fallback\n");
#endif
	std::fprintf(stderr, "[fb test] lock and restoration behavior observed with simulated syscalls\n");
	std::fprintf(stderr, "[fb test] injected restore failures did not prevent unlocking\n");
	return 0;
}
