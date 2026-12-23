#!/usr/bin/env python3

import argparse
import contextlib
import errno
import fcntl
import os
import stat
import sys


_READY = b"READY\n"
_ARMED = b"ARMED\n"
_BOOTING = b"BOOT1\n"
_STATE = "state"
_DIR_FLAGS = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW | os.O_CLOEXEC
_FILE_FLAGS = os.O_RDWR | os.O_NOFOLLOW | os.O_CLOEXEC | os.O_NONBLOCK


def _check_directory(fd):
	info = os.fstat(fd)
	if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.geteuid() or info.st_mode & 0o077:
		raise ValueError("guard directory must be private and owned by the current user")


def _check_state(directory_fd, fd):
	info = os.fstat(fd)
	path_info = os.stat(_STATE, dir_fd=directory_fd, follow_symlinks=False)
	if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.geteuid() or
		info.st_mode & 0o077 or info.st_nlink != 1 or
		(info.st_dev, info.st_ino) != (path_info.st_dev, path_info.st_ino)):
		raise ValueError("guard state must be a private, unchanged regular file")


def _write_all(fd, data):
	offset = 0
	while offset < len(data):
		written = os.write(fd, data[offset:])
		if not written:
			raise OSError(errno.EIO, "guard state write made no progress")
		offset += written


def provision(path):
	"""Provision once, while graphics are independently known to be safe."""
	parent, name = os.path.split(os.path.abspath(os.fspath(path)))
	with contextlib.ExitStack() as stack:
		parent_fd = os.open(parent, _DIR_FLAGS)
		stack.callback(os.close, parent_fd)
		os.mkdir(name, 0o700, dir_fd=parent_fd)
		directory_fd = os.open(name, _DIR_FLAGS, dir_fd=parent_fd)
		stack.callback(os.close, directory_fd)
		_check_directory(directory_fd)
		state_fd = os.open(_STATE, _FILE_FLAGS | os.O_CREAT | os.O_EXCL, 0o600, dir_fd=directory_fd)
		stack.callback(os.close, state_fd)
		_check_state(directory_fd, state_fd)
		_write_all(state_fd, _READY)
		os.fsync(state_fd)
		os.fsync(directory_fd)
		os.fsync(parent_fd)


class TrialGuard:
	def __init__(self, directory_fd, state_fd):
		self._directory_fd = directory_fd
		self._state_fd = state_fd
		self._active = True
		self._boot_started = False

	def _check(self):
		if not self._active:
			raise RuntimeError("guard is no longer locked")
		_check_directory(self._directory_fd)
		_check_state(self._directory_fd, self._state_fd)

	def is_armed(self):
		self._check()
		os.lseek(self._state_fd, 0, os.SEEK_SET)
		state = os.read(self._state_fd, 32)
		if state == _ARMED:
			return True
		if state == _READY:
			return False
		if state == _BOOTING:
			raise ValueError("boot logo transition was interrupted")
		raise ValueError("guard state is invalid")

	def require_ready(self):
		if self.is_armed():
			raise RuntimeError("guard is armed")

	def arm(self):
		self.require_ready()
		os.lseek(self._state_fd, 0, os.SEEK_SET)
		_write_all(self._state_fd, _ARMED)
		os.fsync(self._state_fd)

	def begin_boot(self):
		self.require_ready()
		os.lseek(self._state_fd, 0, os.SEEK_SET)
		_write_all(self._state_fd, _BOOTING)
		os.fsync(self._state_fd)
		self._boot_started = True

	def finish_boot(self):
		self._check()
		if not self._boot_started:
			raise RuntimeError("boot logo transition was not started by this guard")
		os.lseek(self._state_fd, 0, os.SEEK_SET)
		if os.read(self._state_fd, 32) != _BOOTING:
			raise ValueError("boot logo transition state changed")
		os.lseek(self._state_fd, 0, os.SEEK_SET)
		_write_all(self._state_fd, _READY)
		os.fsync(self._state_fd)
		self._boot_started = False


@contextlib.contextmanager
def locked_guard(path):
	"""Hold this lock across the entire protected graphics transition."""
	with contextlib.ExitStack() as stack:
		directory_fd = os.open(path, _DIR_FLAGS)
		stack.callback(os.close, directory_fd)
		_check_directory(directory_fd)
		state_fd = os.open(_STATE, _FILE_FLAGS, dir_fd=directory_fd)
		stack.callback(os.close, state_fd)
		_check_state(directory_fd, state_fd)
		fcntl.flock(state_fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
		_check_state(directory_fd, state_fd)
		guard = TrialGuard(directory_fd, state_fd)
		try:
			yield guard
		finally:
			guard._active = False


def main():
	parser = argparse.ArgumentParser(description="Inspect an experimental EGL guard without changing it")
	parser.add_argument("path", help="explicitly provisioned guard directory")
	args = parser.parse_args()
	try:
		with locked_guard(args.path) as guard:
			armed = guard.is_armed()
	except BlockingIOError:
		print("[EGL guard] Guard is busy; state is unknown", file=sys.stderr)
		return 2
	except (OSError, ValueError) as error:
		print("[EGL guard] Cannot inspect guard: %s" % error, file=sys.stderr)
		return 2
	print("[EGL guard] State: %s" % ("ARMED" if armed else "READY"))
	print("[EGL guard] Inspection only; graphics safety and display release are not established")
	return 1 if armed else 0


if __name__ == "__main__":
	sys.exit(main())
