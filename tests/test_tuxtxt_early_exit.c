#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

extern int tuxtxt_run_ui(int pid, int demux);

static int count_descriptors(const struct stat *framebuffer)
{
	DIR *dir = opendir("/proc/self/fd");
	if (!dir)
		return -1;

	int count = 0;
	for (;;) {
		errno = 0;
		struct dirent *entry = readdir(dir);
		if (!entry) {
			int error = errno;
			if (closedir(dir) != 0 && !error)
				error = errno;
			if (error) {
				errno = error;
				return -1;
			}
			return count;
		}
		char *end;
		errno = 0;
		long value = strtol(entry->d_name, &end, 10);
		if (errno || *end || end == entry->d_name || value < 0 || value > INT_MAX)
			continue;
		struct stat descriptor;
		if (fstat((int)value, &descriptor) == 0 &&
			descriptor.st_dev == framebuffer->st_dev &&
			descriptor.st_ino == framebuffer->st_ino)
			++count;
	}
}

int main(int argc, char **argv)
{
	struct stat fake, fb0, fb_path, input;
	if (argc != 2 || stat(argv[1], &fake) != 0 || !S_ISREG(fake.st_mode) ||
		stat("/dev/fb0", &fb0) != 0 || stat("/dev/fb/0", &fb_path) != 0 ||
		!S_ISREG(fb0.st_mode) || !S_ISREG(fb_path.st_mode) ||
		fb0.st_dev != fake.st_dev || fb0.st_ino != fake.st_ino ||
		fb_path.st_dev != fake.st_dev || fb_path.st_ino != fake.st_ino) {
		fprintf(stderr, "Unsafe test setup: fake framebuffer not verified\n");
		return 1;
	}
	if (stat("/dev/input/event0", &input) == 0 || errno != ENOENT) {
		fprintf(stderr, "Unsafe test setup: input device may be accessible\n");
		return 1;
	}

	int watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (watch < 0 || inotify_add_watch(watch, argv[1], IN_OPEN) < 0) {
		perror("inotify");
		return 1;
	}
	int before = count_descriptors(&fake);
	if (before < 0) {
		perror("count descriptors before");
		return 1;
	}
	int result = tuxtxt_run_ui(1, 0);
	int after = count_descriptors(&fake);
	if (after < 0) {
		perror("count descriptors after");
		return 1;
	}

	union {
		char bytes[4096];
		struct inotify_event alignment;
	} events;
	ssize_t size = read(watch, events.bytes, sizeof(events.bytes));
	int opened = 0;
	if (size > 0) {
		for (ssize_t offset = 0; offset < size;) {
			struct inotify_event *event = (struct inotify_event *)(events.bytes + offset);
			if (event->mask & IN_OPEN)
				opened = 1;
			offset += sizeof(*event) + event->len;
		}
	} else if (size < 0 && errno != EAGAIN) {
		perror("inotify read");
		return 1;
	}
	if (close(watch) != 0) {
		perror("inotify close");
		return 1;
	}
	if (!opened || result != -1 || after < before) {
		fprintf(stderr, "Unexpected test path: opened=%d result=%d before=%d after=%d\n",
			opened, result, before, after);
		return 1;
	}
	printf("TuxTxt returned %d after opening the fake framebuffer\n", result);
	printf("Fake framebuffer descriptors before=%d after=%d\n", before, after);
	if (after > before)
		puts("RESULT: framebuffer descriptor remained open");
	else
		puts("RESULT: no framebuffer descriptor remained open");
	return 0;
}
