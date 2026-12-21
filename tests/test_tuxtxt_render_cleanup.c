#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <tuxtxt_def.h>

extern void tuxtxt_SetRenderingDefaults(tstRenderInfo *info);
extern void tuxtxt_EndRendering(tstRenderInfo *info);

void writeproc(const char *path, const char *value)
{
	(void)path;
	(void)value;
	fputs("Unexpected writeproc call\n", stderr);
	abort();
}

static int is_open(int fd)
{
	if (fcntl(fd, F_GETFD) >= 0)
		return 1;
	if (errno == EBADF)
		return 0;
	perror("fcntl");
	return -1;
}

int main(int argc, char **argv)
{
	struct stat fake, fb0, fb_path;
	if (argc != 2 || stat(argv[1], &fake) != 0 || !S_ISREG(fake.st_mode) ||
		stat("/dev/fb0", &fb0) != 0 || stat("/dev/fb/0", &fb_path) != 0 ||
		!S_ISREG(fb0.st_mode) || !S_ISREG(fb_path.st_mode) ||
		fb0.st_dev != fake.st_dev || fb0.st_ino != fake.st_ino ||
		fb_path.st_dev != fake.st_dev || fb_path.st_ino != fake.st_ino) {
		fputs("Unsafe test setup: fake framebuffer not verified\n", stderr);
		return 1;
	}

	int retained[3] = {-1, -1, -1};
	int leaks = 0;
	for (int cycle = 0; cycle < 3; ++cycle) {
		tstRenderInfo info;
		tuxtxt_SetRenderingDefaults(&info);
		int original = open("/dev/fb0", O_RDWR);
		if (original < 0 || ftruncate(original, 4096) != 0) {
			perror("prepare fake framebuffer");
			return 1;
		}
		info.fb = original;
		info.fix_screeninfo.smem_len = 4096;
		info.fix_screeninfo.line_length = 4;
		info.var_screeninfo.xres = 1;
		info.var_screeninfo.yres = 1;
		info.lfb = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, original, 0);
		if (info.lfb == MAP_FAILED) {
			perror("mmap");
			return 1;
		}
		int watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
		if (watch < 0 || inotify_add_watch(watch, argv[1], IN_OPEN) < 0) {
			perror("inotify");
			return 1;
		}

		tuxtxt_EndRendering(&info);
		int original_open = is_open(original);
		int replacement_open = info.fb >= 0 ? is_open(info.fb) : -1;
		union {
			char bytes[4096];
			struct inotify_event alignment;
		} events;
		ssize_t size = read(watch, events.bytes, sizeof(events.bytes));
		int opened = 0;
		for (ssize_t offset = 0; size > 0 && offset < size;) {
			struct inotify_event *event = (struct inotify_event *)(events.bytes + offset);
			if (event->mask & IN_OPEN)
				opened = 1;
			offset += sizeof(*event) + event->len;
		}
		if (size < 0 && errno != EAGAIN) {
			perror("inotify read");
			return 1;
		}
		if (close(watch) != 0) {
			perror("inotify close");
			return 1;
		}
		if (!opened || original_open < 0 || replacement_open != 0 ||
			(original_open && original == info.fb)) {
			fprintf(stderr, "Unexpected cleanup: opened=%d original=%d replacement=%d\n",
				opened, original_open, replacement_open);
			return 1;
		}
		if (original_open) {
			retained[cycle] = original;
			++leaks;
		}
		printf("Cycle %d: original framebuffer descriptor %s\n", cycle + 1,
			original_open ? "remained open" : "closed");
	}

	for (int i = 0; i < 3; ++i) {
		if (retained[i] >= 0 && close(retained[i]) != 0) {
			perror("close retained descriptor");
			return 1;
		}
	}
	printf("RESULT: %d of 3 original framebuffer descriptors remained open\n", leaks);
	return 0;
}
