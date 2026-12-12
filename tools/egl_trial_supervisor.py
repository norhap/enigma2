#!/usr/bin/env python3

import argparse
import os
import select
import signal
import subprocess
import sys
import time


CONFIRM_ENV = "E2EGL_CONFIRM_FD"
ACK_ENV = "E2EGL_ACK_FD"


def exit_status(status, confirmed):
	if status < 0:
		return 128 - status
	return status if confirmed or status else 125


def supervise(command, timeout):
	confirm_read, confirm_write = os.pipe()
	ack_read, ack_write = os.pipe()
	env = os.environ.copy()
	state_dir = env.pop("E2EGL_SUPERVISOR_STATE_DIR", None)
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
	confirmed = False
	failure = None
	try:
		while True:
			status = child.poll()
			if status is not None:
				if not confirmed:
					print("[EGL trial] Child exited before confirmation", file=sys.stderr)
				return exit_status(status, confirmed)
			for signum in pending_signals:
				child.send_signal(signum)
			pending_signals.clear()
			if confirmed:
				time.sleep(0.1)
				continue
			remaining = deadline - time.monotonic()
			if remaining <= 0:
				failure = "Confirmation timed out"
				break
			readable, _, _ = select.select([confirm_read], [], [], min(remaining, 0.1))
			if readable:
				request = os.read(confirm_read, 1)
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
					os.write(ack_write, b"\x06")
					if state_dir:
						with open(os.path.join(state_dir, "confirmed"), "x", encoding="ascii") as marker:
							marker.write("confirmed\n")
				except OSError as error:
					failure = "Unable to acknowledge or record confirmation: %s" % error
					break
				confirmed = True
				print("[EGL trial] Confirmation received", file=sys.stderr)
		print("[EGL trial] %s; stopping trial process" % failure, file=sys.stderr)
		child.terminate()
		try:
			child.wait(timeout=2)
		except subprocess.TimeoutExpired:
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
				child.kill()
				child.wait()
		for signum, handler in old_handlers.items():
			signal.signal(signum, handler)
		os.close(confirm_read)
		os.close(ack_write)


def main():
	parser = argparse.ArgumentParser(description="Supervise a temporary EGL trial")
	parser.add_argument("timeout", type=float, help="confirmation timeout in seconds")
	parser.add_argument("command", nargs=argparse.REMAINDER)
	args = parser.parse_args()
	if not 0 < args.timeout < 3600 or not args.command:
		parser.error("a timeout between 0 and 3600 seconds and a command are required")
	return supervise(args.command, args.timeout)


if __name__ == "__main__":
	sys.exit(main())
