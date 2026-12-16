import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


TOOLS = Path(__file__).resolve().parents[1] / "tools"
if os.name == "posix":
	sys.path.insert(0, str(TOOLS))
	import egl_trial_guard as guard


@unittest.skipUnless(os.name == "posix", "requires POSIX file locking")
class EglTrialGuardTest(unittest.TestCase):
	def setUp(self):
		self.temp = tempfile.TemporaryDirectory()
		self.addCleanup(self.temp.cleanup)
		self.path = Path(self.temp.name) / "guard"
		guard.provision(self.path)

	def test_guard_stays_armed_when_owner_is_killed(self):
		code = (
			"import sys,time; sys.path.insert(0, sys.argv[1]); "
			"import egl_trial_guard as g; "
			"exec(\"with g.locked_guard(sys.argv[2]) as lock:\\n"
			" lock.arm()\\n print('armed', flush=True)\\n time.sleep(20)\")"
		)
		process = subprocess.Popen(
			[sys.executable, "-c", code, str(TOOLS), str(self.path)],
			stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
		)
		try:
			readable, _, _ = select.select([process.stdout], [], [], 5)
			self.assertTrue(readable, "owner did not arm the guard")
			self.assertEqual(process.stdout.readline().strip(), "armed")
			process.kill()
			_, stderr = process.communicate(timeout=5)
			self.assertNotEqual(process.returncode, 0, stderr)
			with guard.locked_guard(self.path) as lock:
				self.assertTrue(lock.is_armed())
				with self.assertRaises(RuntimeError):
					lock.require_ready()
		finally:
			if process.poll() is None:
				process.kill()
				process.wait()

	def test_lock_serializes_independent_launchers(self):
		code = (
			"import sys; sys.path.insert(0, sys.argv[1]); import egl_trial_guard as g; "
			"exec(\"try:\\n with g.locked_guard(sys.argv[2]): pass\\n"
			"except BlockingIOError:\\n sys.exit(23)\\nsys.exit(0)\")"
		)
		command = [sys.executable, "-c", code, str(TOOLS), str(self.path)]
		with guard.locked_guard(self.path) as lock:
			self.assertFalse(lock.is_armed())
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 23, result.stderr)
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		with self.assertRaises(RuntimeError):
			lock.is_armed()

	def test_missing_corrupt_or_replaced_state_never_permits_start(self):
		state = self.path / "state"
		with guard.locked_guard(self.path) as lock:
			state.unlink()
			state.write_text("READY\n", encoding="ascii")
			with self.assertRaises(ValueError):
				lock.is_armed()
		state.write_text("broken\n", encoding="ascii")
		state.chmod(0o600)
		with guard.locked_guard(self.path) as lock:
			with self.assertRaises(ValueError):
				lock.is_armed()
		state.unlink()
		with self.assertRaises(FileNotFoundError):
			with guard.locked_guard(self.path):
				pass
		with self.assertRaises(FileExistsError):
			guard.provision(self.path)

	def test_untrusted_files_are_rejected(self):
		state = self.path / "state"
		state.chmod(0o644)
		with self.assertRaises(ValueError):
			with guard.locked_guard(self.path):
				pass
		state.chmod(0o600)
		state.unlink()
		target = Path(self.temp.name) / "target"
		target.write_text("READY\n", encoding="ascii")
		state.symlink_to(target)
		with self.assertRaises(OSError):
			with guard.locked_guard(self.path):
				pass

	def test_sync_failure_does_not_report_success(self):
		with guard.locked_guard(self.path) as lock:
			with mock.patch.object(guard.os, "fsync", side_effect=OSError("simulated sync failure")):
				with self.assertRaisesRegex(OSError, "simulated sync failure"):
					lock.arm()
			self.assertTrue(lock.is_armed())

	def test_partial_write_leaves_invalid_state(self):
		write = os.write

		def fail_after_one_byte(fd, data):
			if len(data) == 6:
				return write(fd, data[:1])
			raise OSError("simulated write failure")

		with guard.locked_guard(self.path) as lock:
			with mock.patch.object(guard.os, "write", side_effect=fail_after_one_byte):
				with self.assertRaisesRegex(OSError, "simulated write failure"):
					lock.arm()
			with self.assertRaises(ValueError):
				lock.require_ready()


if __name__ == "__main__":
	unittest.main()
