import errno
import os
from pathlib import Path
import socket
import stat
import subprocess
import sys
import tempfile
import time
import unittest


SUPERVISOR = Path(__file__).resolve().parents[1] / "tools" / "egl_trial_supervisor.py"
EXECUTABLE = None
FONT = None


class EglTrialGraphicsTest(unittest.TestCase):
	def wait_for(self, path, process, timeout=25):
		deadline = time.monotonic() + timeout
		while not path.exists():
			self.assertIsNone(process.poll(), "graphics test exited before %s" % path.name)
			self.assertLess(time.monotonic(), deadline, "timed out waiting for %s" % path.name)
			time.sleep(0.01)

	def test_stop_signal_exit_policy(self):
		if EXECUTABLE is None:
			self.skipTest("requires graphics test executable")
		for mode, expected in (("working", 0), ("uninitialized", 125), ("closed", 125)):
			with self.subTest(mode=mode):
				env = os.environ.copy()
				env["E2EGL_TEST_STOP_SIGNAL_EXIT"] = mode
				result = subprocess.run([str(EXECUTABLE)], env=env, stdout=subprocess.PIPE,
					stderr=subprocess.STDOUT, text=True, errors="replace", timeout=10)
				self.assertEqual(result.returncode, expected, result.stdout)

	def test_main_rejects_trial_before_graphics_startup(self):
		if EXECUTABLE is None:
			self.skipTest("requires Enigma2 executable")
		executable = EXECUTABLE.with_name("enigma2")
		env = os.environ.copy()
		env["E2EGL_TRIAL_ACTIVE"] = "1"
		env.pop("E2EGL_CONFIRM_FD", None)
		env.pop("E2EGL_ACK_FD", None)
		for value in (None, "-1", "3extra", "999999999999999999999", "999999"):
			with self.subTest(descriptor=value):
				if value is None:
					env.pop("E2EGL_CONFIRM_FD", None)
				else:
					env["E2EGL_CONFIRM_FD"] = value
				env["E2EGL_ACK_FD"] = "3"
				result = subprocess.run([str(executable)], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
					text=True, errors="replace", timeout=10)
				self.assertEqual(result.returncode, 125, result.stdout)
				self.assertIn("[EGL trial]", result.stdout)

		reader, writer = socket.socketpair()
		ack_read, ack_write = os.pipe()
		try:
			env["E2EGL_CONFIRM_FD"] = str(writer.fileno())
			env["E2EGL_ACK_FD"] = str(ack_read)
			result = subprocess.run([str(executable)], env=env, pass_fds=(writer.fileno(), ack_read),
				stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=10)
			self.assertEqual(result.returncode, 125, result.stdout)
			self.assertIn("main renderer is not connected; refusing trial", result.stdout)
			writer.close()
			reader.settimeout(2)
			self.assertEqual(reader.recv(1), b"")
		finally:
			reader.close()
			writer.close()
			os.close(ack_read)
			os.close(ack_write)

		with tempfile.TemporaryDirectory() as state:
			env["E2EGL_SUPERVISOR_STATE_DIR"] = state
			result = subprocess.run(
				[sys.executable, str(SUPERVISOR), "--manual-confirm", "5", str(executable)],
				env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=10,
			)
			self.assertIn(result.returncode, (124, 125), result.stdout)
			self.assertIn("main renderer is not connected; refusing trial", result.stdout)
			self.assertFalse((Path(state) / "confirmed").exists())
			self.assertFalse((Path(state) / "approve").exists())

	def test_supervised_graphics_readiness_and_revocation(self):
		if EXECUTABLE is None or FONT is None:
			self.skipTest("requires graphics test executable and font")
		for scenario in ("approve", "revoke", "resolution", "approved-resolution", "approved-closed", "approved-present-failure", "approved-stop-failure",
			"approved-local-stop-succeeded", "approved-local-stop-failed", "approved-local-stop-timeout",
			"cancel-ready", "approved-cancel"):
			with self.subTest(scenario=scenario), tempfile.TemporaryDirectory() as state, tempfile.TemporaryFile(mode="w+t") as log:
				root = Path(state)
				env = os.environ.copy()
				env["E2EGL_SUPERVISOR_STATE_DIR"] = state
				env["E2EGL_TEST_NATIVE_WINDOW"] = "1"
				env["E2EGL_TEST_TRIAL_CONTINUE"] = str(root / "continue")
				env.pop("E2EGL_TEST_TRIAL_REVOKE", None)
				env.pop("E2EGL_TEST_TRIAL_RESOLUTION", None)
				env.pop("E2EGL_TEST_TRIAL_FATAL", None)
				env.pop("E2EGL_TEST_TRIAL_CLOSE", None)
				env.pop("E2EGL_TEST_TRIAL_PRESENT_FAILURE", None)
				env.pop("E2EGL_TEST_TRIAL_STOP_FAILURE", None)
				env.pop("E2EGL_TEST_TRIAL_LOCAL_STOP", None)
				if scenario == "revoke":
					env["E2EGL_TEST_TRIAL_REVOKE"] = "1"
				elif scenario in ("resolution", "approved-resolution"):
					env["E2EGL_TEST_TRIAL_RESOLUTION"] = "1"
					if scenario == "approved-resolution":
						env["E2EGL_TEST_TRIAL_FATAL"] = "1"
				elif scenario == "approved-closed":
					env["E2EGL_TEST_TRIAL_CLOSE"] = "1"
				elif scenario == "approved-present-failure":
					env["E2EGL_TEST_TRIAL_PRESENT_FAILURE"] = "1"
				elif scenario == "approved-stop-failure":
					env["E2EGL_TEST_TRIAL_STOP_FAILURE"] = "1"
				elif scenario.startswith("approved-local-stop-"):
					env["E2EGL_TEST_TRIAL_LOCAL_STOP"] = scenario.rsplit("-", 1)[1]
				process = subprocess.Popen(
					[sys.executable, str(SUPERVISOR), "--manual-confirm", "30", str(EXECUTABLE), str(FONT)],
					env=env, stdout=log, stderr=subprocess.STDOUT,
				)
				try:
					approval = root / "approve"
					self.wait_for(approval, process)
					self.assertTrue(stat.S_ISFIFO(approval.stat().st_mode))
					self.assertFalse((root / "confirmed").exists())
					approved = scenario == "approve" or scenario.startswith("approved-")
					if approved:
						deadline = time.monotonic() + 5
						while True:
							try:
								fd = os.open(approval, os.O_WRONLY | os.O_NONBLOCK)
								break
							except OSError as error:
								if error.errno != errno.ENXIO or time.monotonic() >= deadline:
									raise
								self.assertIsNone(process.poll(), "supervisor exited before approval")
								time.sleep(0.01)
						try:
							os.write(fd, b"\x01")
						finally:
							os.close(fd)
						self.wait_for(root / "confirmed", process)
					if scenario in ("cancel-ready", "approved-cancel"):
						cancel = root / "cancel"
						self.assertTrue(stat.S_ISFIFO(cancel.stat().st_mode))
						fd = os.open(cancel, os.O_WRONLY | os.O_NONBLOCK)
						try:
							os.write(fd, b"\x01")
						finally:
							os.close(fd)
					else:
						(root / "continue").touch()
					status = process.wait(timeout=45)
					log.seek(0)
					output = log.read()
					expected_status = 0 if scenario == "approve" else 125 if scenario == "approved-stop-failure" or scenario.startswith("approved-local-stop-") else 124
					self.assertEqual(status, expected_status, output)
					expected = {
						"approve": "Manual confirmation received",
						"revoke": "Child readiness channel closed or revoked",
						"resolution": "Child readiness channel closed or revoked",
						"approved-resolution": "Child reported fatal or invalid trial event",
						"approved-closed": "Child readiness channel closed unexpectedly",
						"approved-present-failure": "Child reported fatal or invalid trial event",
						"approved-stop-failure": "Manual confirmation received",
						"approved-local-stop-succeeded": "[EGL test] supervised local stop succeeded",
						"approved-local-stop-failed": "[EGL test] supervised local stop failed",
						"approved-local-stop-timeout": "[EGL test] supervised local stop timeout",
						"cancel-ready": "Manual cancellation requested",
						"approved-cancel": "Manual cancellation requested",
					}
					self.assertIn(expected[scenario], output)
					self.assertEqual((root / "confirmed").exists(), approved)
					self.assertFalse((root / "cancel").exists())
				finally:
					if process.poll() is None:
						process.terminate()
						try:
							process.wait(timeout=5)
						except subprocess.TimeoutExpired:
							process.kill()
							process.wait()


if __name__ == "__main__":
	if len(sys.argv) != 3:
		raise SystemExit("usage: test_egl_trial_graphics.py EXECUTABLE FONT")
	EXECUTABLE = Path(sys.argv[1]).resolve()
	FONT = Path(sys.argv[2]).resolve()
	unittest.main(argv=[sys.argv[0]])
