import errno
import os
from pathlib import Path
import select
import signal
import stat
import subprocess
import sys
import tempfile
import time
import unittest


SUPERVISOR = Path(__file__).resolve().parents[1] / "tools" / "egl_trial_supervisor.py"


@unittest.skipUnless(os.name == "posix", "requires POSIX descriptor passing")
class EglTrialSupervisorTest(unittest.TestCase):
	def run_trial(self, code, timeout=1, env=None, options=()):
		return subprocess.run(
			[sys.executable, str(SUPERVISOR), *options, str(timeout), sys.executable, "-c", code],
			capture_output=True, text=True, timeout=8, env=env,
		)

	def test_heartbeat_keeps_confirmed_child_alive(self):
		result = self.run_trial(
			"import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
			"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"exec(\"for i in range(8):\\n os.write(fd, b'\\\\x04'); time.sleep(0.2)\"); "
			"os.write(fd, b'\\x03')",
			options=("--heartbeat-timeout", "1.0"),
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertNotIn("heartbeat timed out", result.stderr)

	def test_only_heartbeat_extends_watchdog(self):
		result = self.run_trial(
			"import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
			"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"os.write(fd, b'\\x04'); "
			"exec(\"while True:\\n os.write(fd, b'\\\\x01'); time.sleep(0.05)\")",
			options=("--heartbeat-timeout", "1.0"),
		)
		self.assertEqual(result.returncode, 124, result.stderr)
		self.assertIn("Child heartbeat timed out", result.stderr)

	def test_heartbeat_timeout_still_applies_after_clean_close(self):
		result = self.run_trial(
			"import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
			"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"os.write(fd, b'\\x04\\x03'); os.close(fd); time.sleep(20)",
			options=("--heartbeat-timeout", "1.0"),
		)
		self.assertEqual(result.returncode, 124, result.stderr)
		self.assertIn("Child heartbeat timed out", result.stderr)

	def test_heartbeat_is_not_accepted_without_opt_in(self):
		result = self.run_trial(
			"import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
			"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"os.write(fd, b'\\x04'); time.sleep(2)"
		)
		self.assertEqual(result.returncode, 124, result.stderr)
		self.assertIn("Child reported fatal or invalid trial event", result.stderr)

	def test_invalid_heartbeat_timeouts_are_rejected(self):
		for timeout in ("0", "-1", "nan", "inf", "3600"):
			with self.subTest(timeout=timeout):
				result = self.run_trial("print('started')", options=("--heartbeat-timeout", timeout))
				self.assertEqual(result.returncode, 2, result.stderr)
				self.assertIn("heartbeat timeout must be", result.stderr)
				self.assertNotIn("started", result.stdout)

	def test_confirmation_acknowledged_and_child_exits_normally(self):
		result = self.run_trial(
			"import os,time; "
			"os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); "
			"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"time.sleep(0.5); "
			"os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x03'); "
			"print('confirmed')",
			timeout=0.25,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(result.stdout.strip(), "confirmed")

	def test_opt_in_notifies_automatic_approval(self):
		result = self.run_trial(
			"import os,socket; "
			"s=socket.socket(fileno=int(os.environ['E2EGL_CONFIRM_FD'])); "
			"s.settimeout(3); s.sendall(b'\\x01'); "
			"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"assert s.recv(1) == b'\\x05'; s.sendall(b'\\x03')",
			options=("--notify-approval",),
		)
		self.assertEqual(result.returncode, 0, result.stderr)

	def test_approval_notification_is_opt_in(self):
		result = self.run_trial(
			"import os,socket,select; "
			"s=socket.socket(fileno=int(os.environ['E2EGL_CONFIRM_FD'])); "
			"s.sendall(b'\\x01'); "
			"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"assert not select.select([s], [], [], 0.1)[0]; s.sendall(b'\\x03')",
		)
		self.assertEqual(result.returncode, 0, result.stderr)

	def test_opt_in_notifies_only_after_manual_approval(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			code = (
				"import os,socket,select; "
				"s=socket.socket(fileno=int(os.environ['E2EGL_CONFIRM_FD'])); "
				"s.sendall(b'\\x01'); "
				"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
				"assert not select.select([s], [], [], 0.1)[0]; "
				"print('ready', flush=True); s.settimeout(3); "
				"assert s.recv(1) == b'\\x05'; s.sendall(b'\\x03')"
			)
			process = subprocess.Popen(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "--notify-approval",
				 "4", sys.executable, "-c", code],
				stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
			)
			try:
				readable, _, _ = select.select([process.stdout], [], [], 5)
				self.assertTrue(readable, "child did not signal readiness")
				self.assertEqual(process.stdout.readline().strip(), "ready")
				self.assertFalse((Path(state) / "confirmed").exists())
				with open(Path(state) / "approve", "wb", buffering=0) as fifo:
					fifo.write(b"\x01")
				_, stderr = process.communicate(timeout=5)
				self.assertEqual(process.returncode, 0, stderr)
				self.assertTrue((Path(state) / "confirmed").exists())
			finally:
				if process.poll() is None:
					process.kill()
					process.wait()

	def test_readiness_channel_accepts_nonblocking_socket_send(self):
		result = self.run_trial(
			"import os,socket,time; "
			"s=socket.socket(fileno=int(os.environ['E2EGL_CONFIRM_FD'])); "
			"assert s.send(b'\\x01', socket.MSG_DONTWAIT | socket.MSG_NOSIGNAL) == 1; "
			"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"time.sleep(0.7); s.send(b'\\x03')",
			timeout=0.5,
		)
		self.assertEqual(result.returncode, 0, result.stderr)

	def test_fatal_event_after_confirmation_stops_child_even_if_it_exits(self):
		for event in (b"\x02", b"\x7f"):
			for ending in ("time.sleep(20)", "os._exit(0)"):
				with self.subTest(event=event, ending=ending):
					result = self.run_trial(
						"import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
						"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
						"os.write(fd, b'\\x00' + %r); " % event + ending,
					)
					self.assertEqual(result.returncode, 124, result.stderr)
					self.assertIn("Child reported fatal or invalid trial event", result.stderr)

	def test_normal_post_confirmation_events_and_channel_close_preserve_exit(self):
		result = self.run_trial(
			"import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
			"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"os.write(fd, b'\\x00\\x01\\x00\\x03'); os.close(fd); time.sleep(0.3); raise SystemExit(7)",
		)
		self.assertEqual(result.returncode, 7, result.stderr)

	def test_unannounced_close_after_confirmation_stops_trial(self):
		for ending in ("time.sleep(20)", "os._exit(0)"):
			with self.subTest(ending=ending):
				result = self.run_trial(
					"import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
					"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
					"os.close(fd); " + ending,
				)
				self.assertEqual(result.returncode, 124, result.stderr)
				self.assertIn("Child readiness channel closed unexpectedly", result.stderr)

	def test_unannounced_close_after_confirmation_preserves_nonzero_exit(self):
		result = self.run_trial(
			"import os; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
			"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"os.close(fd); os._exit(7)",
		)
		self.assertEqual(result.returncode, 7, result.stderr)

	def test_unconfirmed_child_is_stopped(self):
		result = self.run_trial("import time; time.sleep(20)", timeout=0.2)
		self.assertEqual(result.returncode, 124, result.stderr)
		self.assertIn("Confirmation timed out", result.stderr)

	def test_ignoring_termination_is_escalated(self):
		result = self.run_trial(
			"import signal,time; signal.signal(signal.SIGTERM, signal.SIG_IGN); time.sleep(20)",
			timeout=0.5,
		)
		self.assertEqual(result.returncode, 124, result.stderr)
		self.assertIn("Confirmation timed out", result.stderr)
		self.assertIn("Child did not stop after SIGTERM; sending SIGKILL", result.stderr)

	def test_closed_confirmation_channel_fails(self):
		result = self.run_trial(
			"import os,time; os.close(int(os.environ['E2EGL_CONFIRM_FD'])); time.sleep(20)"
		)
		self.assertEqual(result.returncode, 124, result.stderr)
		self.assertIn("Confirmation channel closed or invalid", result.stderr)

	def test_invalid_confirmation_fails(self):
		result = self.run_trial(
			"import os,time; os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x00'); time.sleep(20)"
		)
		self.assertEqual(result.returncode, 124, result.stderr)
		self.assertIn("Confirmation channel closed or invalid", result.stderr)

	def test_early_child_exit_is_preserved(self):
		result = self.run_trial("raise SystemExit(7)")
		self.assertEqual(result.returncode, 7, result.stderr)
		self.assertIn("Child exited before confirmation", result.stderr)

	def test_successful_exit_without_confirmation_is_failure(self):
		result = self.run_trial("pass")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Child exited before confirmation", result.stderr)

	def test_signal_is_forwarded_to_child(self):
		import signal
		process = subprocess.Popen(
			[sys.executable, str(SUPERVISOR), "5", sys.executable, "-c",
			 "import time; print('ready', flush=True); time.sleep(20)"],
			stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
		)
		try:
			ready, _, _ = select.select([process.stdout], [], [], 5)
			self.assertTrue(ready, "child did not start")
			self.assertEqual(process.stdout.readline().strip(), "ready")
			process.send_signal(signal.SIGTERM)
			_, stderr = process.communicate(timeout=5)
			self.assertEqual(process.returncode, 128 + signal.SIGTERM, stderr)
		finally:
			if process.poll() is None:
				process.kill()
				process.wait()

	def test_launcher_confirmation_marker_is_private_and_session_scoped(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			env["E2EGL_CHILD_LD_PRELOAD"] = ""
			result = self.run_trial(
				"import os; "
				"assert 'E2EGL_SUPERVISOR_STATE_DIR' not in os.environ; "
				"assert 'E2EGL_CHILD_LD_PRELOAD' not in os.environ; "
				"assert os.environ['LD_PRELOAD'] == ''; "
				"os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); "
				"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
				"os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x03')",
				env=env,
			)
			self.assertEqual(result.returncode, 0, result.stderr)
			self.assertEqual((Path(state) / "confirmed").read_text(), "confirmed\n")

	def test_failed_trial_does_not_create_confirmation(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			result = self.run_trial("import time; time.sleep(20)", timeout=0.2, env=env)
			self.assertEqual(result.returncode, 124, result.stderr)
			self.assertFalse((Path(state) / "confirmed").exists())

	def test_confirmation_record_failure_stops_trial(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = str(Path(state) / "missing")
			result = self.run_trial(
				"import os,time; "
				"os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); "
				"os.read(int(os.environ['E2EGL_ACK_FD']), 1); time.sleep(20)",
				env=env,
			)
			self.assertEqual(result.returncode, 124, result.stderr)
			self.assertIn("Unable to acknowledge or record confirmation", result.stderr)

	def test_manual_confirmation_requires_private_state(self):
		env = os.environ.copy()
		env.pop("E2EGL_SUPERVISOR_STATE_DIR", None)
		result = subprocess.run(
			[sys.executable, str(SUPERVISOR), "--manual-confirm", "1", sys.executable, "-c", "print('started')"],
			capture_output=True, text=True, timeout=5, env=env,
		)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertEqual(result.stdout, "")
		self.assertIn("Manual confirmation unavailable", result.stderr)

	def test_manual_confirmation_rejects_non_private_state(self):
		with tempfile.TemporaryDirectory() as state:
			os.chmod(state, 0o755)
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			result = subprocess.run(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "1", sys.executable, "-c", "print('started')"],
				capture_output=True, text=True, timeout=5, env=env,
			)
			self.assertEqual(result.returncode, 125, result.stderr)
			self.assertEqual(result.stdout, "")
			self.assertIn("Manual confirmation unavailable", result.stderr)

	def test_manual_confirmation_waits_for_operator(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			process = subprocess.Popen(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "3", sys.executable, "-c",
				 "import os,time; "
				 "os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); "
				 "assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
				 "print('ready', flush=True); time.sleep(1); os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x03')"],
				stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
			)
			try:
				ready, _, _ = select.select([process.stdout], [], [], 5)
				self.assertTrue(ready, "child did not signal readiness")
				self.assertEqual(process.stdout.readline().strip(), "ready")
				self.assertFalse((Path(state) / "confirmed").exists())
				fifo = Path(state) / "approve"
				self.assertTrue(stat.S_ISFIFO(fifo.stat().st_mode))
				fd = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
				try:
					os.write(fd, b"\x01")
				finally:
					os.close(fd)
				_, stderr = process.communicate(timeout=5)
				self.assertEqual(process.returncode, 0, stderr)
				self.assertEqual((Path(state) / "confirmed").read_text(), "confirmed\n")
				self.assertFalse(fifo.exists())
				self.assertFalse((Path(state) / "cancel").exists())
			finally:
				if process.poll() is None:
					process.kill()
					process.wait()

	def test_queued_events_are_checked_before_manual_approval(self):
		for events in (b"\x04", b"\x04\x00", b"\x04\x02", b"\x04" * 4096 + b"\x00"):
			with self.subTest(events=len(events), last=events[-1]), tempfile.TemporaryDirectory() as state:
				root = Path(state)
				env = os.environ.copy()
				env["E2EGL_SUPERVISOR_STATE_DIR"] = state
				code = (
					"import os,sys,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
					"os.write(fd, b'\\x01'); assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
					"print('ready', flush=True); sys.stdin.readline(); "
					"os.write(fd, bytes.fromhex(sys.argv[1])); print('queued', flush=True); "
					"exec(\"while not os.path.exists(sys.argv[2]):\\n time.sleep(0.01)\"); "
					"os.write(fd, b'\\x03')"
				)
				process = subprocess.Popen(
					[sys.executable, str(SUPERVISOR), "--manual-confirm", "--heartbeat-timeout", "5", "15",
					 sys.executable, "-c", code, events.hex(), str(root / "finish")],
					stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
				)
				try:
					readable, _, _ = select.select([process.stdout], [], [], 5)
					self.assertTrue(readable, "child did not signal readiness")
					self.assertEqual(process.stdout.readline().strip(), "ready")
					os.kill(process.pid, signal.SIGSTOP)
					_, status = os.waitpid(process.pid, os.WUNTRACED)
					self.assertTrue(os.WIFSTOPPED(status))
					process.stdin.write("go\n")
					process.stdin.flush()
					readable, _, _ = select.select([process.stdout], [], [], 5)
					self.assertTrue(readable, "child did not queue its events")
					self.assertEqual(process.stdout.readline().strip(), "queued")
					with open(root / "approve", "wb", buffering=0) as fifo:
						fifo.write(b"\x01")
					os.kill(process.pid, signal.SIGCONT)
					if events == b"\x04":
						deadline = time.monotonic() + 5
						while not (root / "confirmed").exists():
							self.assertIsNone(process.poll(), "supervisor exited before approval")
							self.assertLess(time.monotonic(), deadline, "approval timed out")
							time.sleep(0.01)
						(root / "finish").touch()
					_, stderr = process.communicate(timeout=8)
					self.assertEqual(process.returncode, 0 if events == b"\x04" else 124, stderr)
					self.assertEqual((root / "confirmed").exists(), events == b"\x04")
					if events != b"\x04":
						self.assertIn("Child readiness channel closed or revoked", stderr)
				finally:
					if process.poll() is None:
						os.kill(process.pid, signal.SIGCONT)
						process.terminate()
						process.wait(timeout=8)

	def test_manual_cancellation_after_approval_stops_child(self):
		for close_channel in (False, True):
			with self.subTest(close_channel=close_channel), tempfile.TemporaryDirectory() as state:
				root = Path(state)
				env = os.environ.copy()
				env["E2EGL_SUPERVISOR_STATE_DIR"] = state
				code = (
					"import os,signal,time; signal.signal(signal.SIGTERM, signal.SIG_IGN); "
					"fd=int(os.environ['E2EGL_CONFIRM_FD']); os.write(fd, b'\\x01'); "
					"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
					"print('ready', flush=True); "
				)
				if close_channel:
					code += (
						"from pathlib import Path; gate=Path(%r); " % str(root / "close-channel") +
						"exec(\"while not gate.exists():\\n time.sleep(0.01)\"); "
						"os.write(fd, b'\\x03'); os.close(fd); print('closed', flush=True); "
					)
				code += "time.sleep(20)"
				process = subprocess.Popen(
					[sys.executable, str(SUPERVISOR), "--manual-confirm", "5", sys.executable, "-c", code],
					stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
				)
				try:
					ready, _, _ = select.select([process.stdout], [], [], 5)
					self.assertTrue(ready, "child did not signal readiness")
					self.assertEqual(process.stdout.readline().strip(), "ready")
					with open(root / "approve", "wb", buffering=0) as fifo:
						fifo.write(b"\x01")
					deadline = time.monotonic() + 5
					while not (root / "confirmed").exists():
						self.assertIsNone(process.poll(), "supervisor exited before confirmation")
						self.assertLess(time.monotonic(), deadline, "confirmation timed out")
						time.sleep(0.01)
					cancel = root / "cancel"
					self.assertTrue(stat.S_ISFIFO(cancel.stat().st_mode))
					self.assertEqual(stat.S_IMODE(cancel.stat().st_mode), 0o600)
					if close_channel:
						(root / "close-channel").touch()
						ready, _, _ = select.select([process.stdout], [], [], 5)
						self.assertTrue(ready, "child did not close its channel")
						self.assertEqual(process.stdout.readline().strip(), "closed")
					with open(cancel, "wb", buffering=0) as fifo:
						fifo.write(b"\x01")
					_, stderr = process.communicate(timeout=6)
					self.assertEqual(process.returncode, 124, stderr)
					self.assertIn("Manual cancellation requested", stderr)
					self.assertFalse(cancel.exists())
				finally:
					if process.poll() is None:
						process.kill()
						process.wait()

	def test_manual_cancellation_before_confirmation_stops_child(self):
		for ready in (False, True):
			with self.subTest(ready=ready), tempfile.TemporaryDirectory() as state:
				root = Path(state)
				env = os.environ.copy()
				env["E2EGL_SUPERVISOR_STATE_DIR"] = state
				code = "import os,time; "
				if ready:
					code += (
						"os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); "
						"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
					)
				code += "print('started', flush=True); time.sleep(20)"
				process = subprocess.Popen(
					[sys.executable, str(SUPERVISOR), "--manual-confirm", "5", sys.executable, "-c", code],
					stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
				)
				try:
					readable, _, _ = select.select([process.stdout], [], [], 5)
					self.assertTrue(readable, "child did not start")
					self.assertEqual(process.stdout.readline().strip(), "started")
					cancel = root / "cancel"
					deadline = time.monotonic() + 5
					while not cancel.exists():
						self.assertIsNone(process.poll(), "supervisor exited before cancellation became available")
						self.assertLess(time.monotonic(), deadline, "cancellation channel timed out")
						time.sleep(0.01)
					self.assertTrue(stat.S_ISFIFO(cancel.stat().st_mode))
					self.assertEqual(stat.S_IMODE(cancel.stat().st_mode), 0o600)
					self.assertEqual((root / "approve").exists(), ready)
					while True:
						try:
							fd = os.open(cancel, os.O_WRONLY | os.O_NONBLOCK)
							break
						except OSError as error:
							if error.errno != errno.ENXIO or time.monotonic() >= deadline:
								raise
							time.sleep(0.01)
					try:
						os.write(fd, b"\x01")
					finally:
						os.close(fd)
					_, stderr = process.communicate(timeout=5)
					self.assertEqual(process.returncode, 124, stderr)
					self.assertIn("Manual cancellation requested", stderr)
					self.assertFalse((root / "confirmed").exists())
					self.assertFalse((root / "approve").exists())
					self.assertFalse(cancel.exists())
				finally:
					if process.poll() is None:
						process.kill()
						process.wait()

	def test_manual_trial_rejects_existing_cancellation_channel(self):
		with tempfile.TemporaryDirectory() as state:
			root = Path(state)
			cancel = root / "cancel"
			cancel.write_text("stale")
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			result = subprocess.run(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "3", sys.executable, "-c",
				 "import time; time.sleep(20)"],
				capture_output=True, text=True, env=env, timeout=5,
			)
			self.assertEqual(result.returncode, 124, result.stderr)
			self.assertIn("Unable to create manual cancellation channel", result.stderr)
			self.assertEqual(cancel.read_text(), "stale")
			self.assertFalse((root / "confirmed").exists())

	def test_manual_confirmation_times_out_after_readiness(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			result = subprocess.run(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "0.5", sys.executable, "-c",
				 "import os,time; os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); "
				 "os.read(int(os.environ['E2EGL_ACK_FD']), 1); time.sleep(20)"],
				capture_output=True, text=True, timeout=5, env=env,
			)
			self.assertEqual(result.returncode, 124, result.stderr)
			self.assertIn("Waiting for manual confirmation", result.stderr)
			self.assertIn("Confirmation timed out", result.stderr)
			self.assertFalse((Path(state) / "confirmed").exists())
			self.assertFalse((Path(state) / "approve").exists())

	def test_manual_confirmation_rejects_revoked_readiness(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			result = subprocess.run(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "2", sys.executable, "-c",
				 "import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
				 "os.write(fd, b'\\x01'); os.read(int(os.environ['E2EGL_ACK_FD']), 1); "
				 "os.write(fd, b'\\x00'); time.sleep(20)"],
				capture_output=True, text=True, timeout=5, env=env,
			)
			self.assertEqual(result.returncode, 124, result.stderr)
			self.assertIn("Child readiness channel closed or revoked", result.stderr)
			self.assertFalse((Path(state) / "confirmed").exists())
			self.assertFalse((Path(state) / "approve").exists())

	def test_manual_confirmation_rejects_closed_readiness_channel(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			result = subprocess.run(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "2", sys.executable, "-c",
				 "import os,time; fd=int(os.environ['E2EGL_CONFIRM_FD']); "
				 "os.write(fd, b'\\x01'); os.read(int(os.environ['E2EGL_ACK_FD']), 1); "
				 "os.close(fd); time.sleep(20)"],
				capture_output=True, text=True, timeout=5, env=env,
			)
			self.assertEqual(result.returncode, 124, result.stderr)
			self.assertIn("Child readiness channel closed or revoked", result.stderr)
			self.assertFalse((Path(state) / "confirmed").exists())
			self.assertFalse((Path(state) / "approve").exists())

	def test_manual_confirmation_rejects_existing_channel(self):
		with tempfile.TemporaryDirectory() as state:
			env = os.environ.copy()
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			approval = Path(state) / "approve"
			approval.write_text("stale")
			result = subprocess.run(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "1", sys.executable, "-c",
				 "import os,time; os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); time.sleep(20)"],
				capture_output=True, text=True, timeout=5, env=env,
			)
			self.assertEqual(result.returncode, 124, result.stderr)
			self.assertIn("Unable to acknowledge or record confirmation", result.stderr)
			self.assertEqual(approval.read_text(), "stale")
			self.assertFalse((Path(state) / "confirmed").exists())


if __name__ == "__main__":
	unittest.main()
