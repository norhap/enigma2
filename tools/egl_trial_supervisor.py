#!/usr/bin/env python3

import argparse
import os
import select
import signal
import socket
import stat
import subprocess
import sys
import time


CONFIRM_ENV = "E2EGL_CONFIRM_FD"
ACK_ENV = "E2EGL_ACK_FD"


def exit_status(status, confirmed):
	if status < 0:
		return 128 - status
	return status if confirmed or status else 125


def supervise(command, timeout, manual_confirm=False, heartbeat_timeout=None, notify_approval=False):
	env = os.environ.copy()
	state_dir = env.pop("E2EGL_SUPERVISOR_STATE_DIR", None)
	if manual_confirm:
		try:
			state = os.stat(state_dir, follow_symlinks=False) if state_dir else None
			if not state or not stat.S_ISDIR(state.st_mode) or state.st_uid != os.geteuid() or state.st_mode & 0o077:
				raise ValueError("a private state directory owned by the supervisor is required")
		except (OSError, ValueError) as error:
			print("[EGL trial] Manual confirmation unavailable: %s" % error, file=sys.stderr)
			return 125
	reader, writer = socket.socketpair()
	confirm_read, confirm_write = reader.detach(), writer.detach()
	ack_read, ack_write = os.pipe()
	if "E2EGL_CHILD_LD_PRELOAD" in env:
		env["LD_PRELOAD"] = env.pop("E2EGL_CHILD_LD_PRELOAD")
	env[CONFIRM_ENV] = str(confirm_write)
	env[ACK_ENV] = str(ack_read)
	pending_signals = []
	old_handlers = {}

	def forward_later(signum, frame):
		pending_signals.append(signum)

	for signum in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
		old_handlers[signum] = signal.signal(signum, forward_later)
	try:
		child = subprocess.Popen(command, env=env, pass_fds=(confirm_write, ack_read))
	except OSError as error:
		print("[EGL trial] Unable to start child: %s" % error, file=sys.stderr)
		for signum, handler in old_handlers.items():
			signal.signal(signum, handler)
		os.close(confirm_read)
		os.close(confirm_write)
		os.close(ack_read)
		os.close(ack_write)
		return 125
	os.close(confirm_write)
	os.close(ack_read)

	deadline = time.monotonic() + timeout
	heartbeat_deadline = None
	confirmed = False
	channel_open = True
	closing_normally = False
	ready = False
	approval_fd = None
	approval_path = None
	cancel_fd = None
	cancel_path = None
	failure = None
	try:
		if manual_confirm:
			try:
				path = os.path.join(state_dir, "cancel")
				os.mkfifo(path, 0o600)
				cancel_path = path
				cancel_fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)
			except OSError as error:
				failure = "Unable to create manual cancellation channel: %s" % error
		while True:
			if failure:
				break
			status = child.poll()
			if status is None:
				for signum in pending_signals:
					child.send_signal(signum)
			pending_signals.clear()
			if confirmed:
				if status is None and heartbeat_deadline is not None and time.monotonic() >= heartbeat_deadline:
					failure = "Child heartbeat timed out"
					break
				wait_fds = ([confirm_read] if channel_open else []) + ([cancel_fd] if cancel_fd is not None else [])
				if wait_fds:
					wait = 0 if status is not None else 0.1
					if status is None and heartbeat_deadline is not None:
						wait = min(wait, max(0, heartbeat_deadline - time.monotonic()))
					readable, _, _ = select.select(wait_fds, [], [], wait)
					if status is None and heartbeat_deadline is not None and time.monotonic() >= heartbeat_deadline:
						failure = "Child heartbeat timed out"
						break
					if cancel_fd is not None and cancel_fd in readable:
						os.read(cancel_fd, 4096)
						failure = "Manual cancellation requested"
						break
					if channel_open and confirm_read in readable:
						events = os.read(confirm_read, 4096)
						if not events:
							channel_open = False
							if not closing_normally:
								if status is None:
									try:
										status = child.wait(timeout=0.1)
									except subprocess.TimeoutExpired:
										pass
								if status is not None and status != 0:
									return exit_status(status, True)
								failure = "Child readiness channel closed unexpectedly"
								break
						else:
							for event in events:
								if event == 0x03 and not closing_normally:
									closing_normally = True
								elif event == 0x04 and not closing_normally and heartbeat_timeout is not None:
									heartbeat_deadline = time.monotonic() + heartbeat_timeout
								elif event not in (0x00, 0x01) or closing_normally:
									failure = "Child reported fatal or invalid trial event"
									break
							if failure:
								break
						continue
				if status is not None:
					return exit_status(status, True)
				if not wait_fds:
					time.sleep(0.1)
				continue
			if status is not None:
				print("[EGL trial] Child exited before confirmation", file=sys.stderr)
				return exit_status(status, False)
			remaining = deadline - time.monotonic()
			if remaining <= 0:
				failure = "Confirmation timed out"
				break
			wait_fds = [confirm_read, approval_fd] if ready else [confirm_read]
			if cancel_fd is not None:
				wait_fds.append(cancel_fd)
			readable, _, _ = select.select(wait_fds, [], [], min(remaining, 0.1))
			if cancel_fd is not None and cancel_fd in readable:
				os.read(cancel_fd, 4096)
				failure = "Manual cancellation requested"
				break
			if ready and confirm_read in readable:
				events = os.read(confirm_read, 4096)
				if not events or heartbeat_timeout is None or any(event != 0x04 for event in events):
					failure = "Child readiness channel closed or revoked"
					break
				continue
			if readable:
				request = os.read(approval_fd if ready else confirm_read, 1)
				if ready:
					if request != b"\x01" or time.monotonic() >= deadline or child.poll() is not None:
						failure = "Manual confirmation invalid or too late"
						break
					try:
						os.close(approval_fd)
						approval_fd = None
						os.unlink(approval_path)
						approval_path = None
						with open(os.path.join(state_dir, "confirmed"), "x", encoding="ascii") as marker:
							marker.write("confirmed\n")
						if notify_approval and os.write(confirm_read, b"\x05") != 1:
							raise OSError("approval notification was not sent")
					except OSError as error:
						failure = "Unable to record manual confirmation: %s" % error
						break
					confirmed = True
					if heartbeat_timeout is not None:
						heartbeat_deadline = time.monotonic() + heartbeat_timeout
					print("[EGL trial] Manual confirmation received", file=sys.stderr)
					continue
				if not request:
					try:
						status = child.wait(timeout=min(remaining, 0.1))
					except subprocess.TimeoutExpired:
						pass
					else:
						print("[EGL trial] Child exited before confirmation", file=sys.stderr)
						return exit_status(status, False)
				if request != b"\x01":
					failure = "Confirmation channel closed or invalid"
					break
				if time.monotonic() >= deadline or child.poll() is not None:
					failure = "Confirmation arrived too late"
					break
				try:
					if manual_confirm:
						path = os.path.join(state_dir, "approve")
						os.mkfifo(path, 0o600)
						approval_path = path
						approval_fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)
					os.write(ack_write, b"\x06")
					if state_dir and not manual_confirm:
						with open(os.path.join(state_dir, "confirmed"), "x", encoding="ascii") as marker:
							marker.write("confirmed\n")
					if notify_approval and not manual_confirm and os.write(confirm_read, b"\x05") != 1:
						raise OSError("approval notification was not sent")
				except OSError as error:
					failure = "Unable to acknowledge or record confirmation: %s" % error
					break
				if manual_confirm:
					ready = True
					print("[EGL trial] Waiting for manual confirmation", file=sys.stderr)
					continue
				confirmed = True
				if heartbeat_timeout is not None:
					heartbeat_deadline = time.monotonic() + heartbeat_timeout
				print("[EGL trial] Confirmation received", file=sys.stderr)
		print("[EGL trial] %s; stopping trial process" % failure, file=sys.stderr)
		child.terminate()
		try:
			child.wait(timeout=2)
		except subprocess.TimeoutExpired:
			print("[EGL trial] Child did not stop after SIGTERM; sending SIGKILL", file=sys.stderr)
			child.kill()
			child.wait()
		return 124
	finally:
		if child.poll() is None:
			print("[EGL trial] Supervisor exiting; stopping child", file=sys.stderr)
			child.terminate()
			try:
				child.wait(timeout=2)
			except subprocess.TimeoutExpired:
				print("[EGL trial] Child did not stop after SIGTERM; sending SIGKILL", file=sys.stderr)
				child.kill()
				child.wait()
		for signum, handler in old_handlers.items():
			signal.signal(signum, handler)
		if approval_fd is not None:
			os.close(approval_fd)
		if approval_path is not None:
			try:
				os.unlink(approval_path)
			except OSError as error:
				print("[EGL trial] Unable to remove manual confirmation channel: %s" % error, file=sys.stderr)
		if cancel_fd is not None:
			os.close(cancel_fd)
		if cancel_path is not None:
			try:
				os.unlink(cancel_path)
			except OSError as error:
				print("[EGL trial] Unable to remove manual cancellation channel: %s" % error, file=sys.stderr)
		os.close(confirm_read)
		os.close(ack_write)


def main():
	parser = argparse.ArgumentParser(description="Supervise a temporary EGL trial")
	parser.add_argument("--manual-confirm", action="store_true", help="require a separate manual confirmation after child readiness")
	parser.add_argument("--notify-approval", action="store_true", help="notify the child after trial approval")
	parser.add_argument("--heartbeat-timeout", type=float, help="experimental heartbeat timeout after confirmation, in seconds")
	parser.add_argument("timeout", type=float, help="confirmation timeout in seconds")
	parser.add_argument("command", nargs=argparse.REMAINDER)
	args = parser.parse_args()
	if not 0 < args.timeout < 3600 or not args.command:
		parser.error("a timeout between 0 and 3600 seconds and a command are required")
	if args.heartbeat_timeout is not None and not 0 < args.heartbeat_timeout < 3600:
		parser.error("heartbeat timeout must be between 0 and 3600 seconds")
	return supervise(args.command, args.timeout, manual_confirm=args.manual_confirm,
		heartbeat_timeout=args.heartbeat_timeout, notify_approval=args.notify_approval)


if __name__ == "__main__":
	sys.exit(main())
