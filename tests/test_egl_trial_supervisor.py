import os
from pathlib import Path
import subprocess
import sys
import unittest


SUPERVISOR = Path(__file__).resolve().parents[1] / "tools" / "egl_trial_supervisor.py"


@unittest.skipUnless(os.name == "posix", "requires POSIX descriptor passing")
class EglTrialSupervisorTest(unittest.TestCase):
	def run_trial(self, code, timeout=1):
		return subprocess.run(
			[sys.executable, str(SUPERVISOR), str(timeout), sys.executable, "-c", code],
			capture_output=True, text=True, timeout=8,
		)

	def test_confirmation_acknowledged_and_child_exits_normally(self):
		result = self.run_trial(
			"import os,time; "
			"os.write(int(os.environ['E2EGL_CONFIRM_FD']), b'\\x01'); "
			"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'; "
			"time.sleep(0.5); "
			"print('confirmed')",
			timeout=0.25,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(result.stdout.strip(), "confirmed")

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


if __name__ == "__main__":
	unittest.main()
