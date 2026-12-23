import errno
import os
from pathlib import Path
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import time
import unittest

from test_egl_trial_launcher import launcher_function, launcher_loop_entry


SUPERVISOR = Path(__file__).resolve().parents[1] / "tools" / "egl_trial_supervisor.py"
GUARDED_LAUNCH = SUPERVISOR.with_name("egl_trial_guarded_launch.py")
EXPERIMENTAL_START = SUPERVISOR.with_name("egl_trial_experimental_start.py")
EXECUTABLE = None
FONT = None

if os.name == "posix":
	from test_egl_trial_launcher import guard


class EglTrialGraphicsTest(unittest.TestCase):
	def fail_with_trial_output(self, error, log):
		size = os.fstat(log.fileno()).st_size
		output = os.pread(log.fileno(), min(size, 65536), max(0, size - 65536))
		self.fail("%s\nTrial output (last 65536 bytes):\n%s" % (error, output.decode("utf-8", errors="replace")))

	def wait_for(self, path, process, timeout=25):
		deadline = time.monotonic() + timeout
		while not path.exists():
			self.assertIsNone(process.poll(), "graphics test exited before %s" % path.name)
			self.assertLess(time.monotonic(), deadline, "timed out waiting for %s" % path.name)
			time.sleep(0.01)

	def approve(self, path, process):
		deadline = time.monotonic() + 5
		while True:
			try:
				fd = os.open(path, os.O_WRONLY | os.O_NONBLOCK)
				break
			except OSError as error:
				if error.errno != errno.ENXIO or time.monotonic() >= deadline:
					raise
				self.assertIsNone(process.poll(), "trial exited before approval")
				time.sleep(0.01)
		try:
			os.write(fd, b"\x01")
		finally:
			os.close(fd)

	@unittest.skipUnless(os.name == "posix", "requires POSIX pread")
	def test_early_exit_reports_trial_output(self):
		with tempfile.TemporaryDirectory() as state, tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			process = subprocess.Popen(
				[sys.executable, "-c", "import sys; print('simulated graphics failure', flush=True); sys.exit(42)"],
				stdout=log, stderr=subprocess.STDOUT,
			)
			process.wait(timeout=5)
			with self.assertRaises(AssertionError) as failure:
				try:
					self.wait_for(Path(state) / "approve", process)
				except AssertionError as error:
					self.fail_with_trial_output(error, log)
			self.assertIn("graphics test exited before approve", str(failure.exception))
			self.assertIn("simulated graphics failure", str(failure.exception))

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

	def test_main_trial_graphics_initialization(self):
		if EXECUTABLE is None or FONT is None:
			self.skipTest("requires graphics test executable and font")
		for scenario in ("selected", "failed", "cleanup-pending", "direct",
			"direct-resolution-failure", "direct-teletext-failure"):
			with self.subTest(scenario=scenario):
				env = os.environ.copy()
				env["E2EGL_TEST_MAIN_TRIAL_INIT"] = scenario
				result = subprocess.run([str(EXECUTABLE), str(FONT)], env=env, stdout=subprocess.PIPE,
					stderr=subprocess.STDOUT, text=True, errors="replace", timeout=30)
				self.assertEqual(result.returncode, 0, result.stdout)
				self.assertIn("[EGL main trial] isolated initialization passed: " + scenario, result.stdout)

	def test_main_rejects_trial_before_graphics_startup(self):
		if EXECUTABLE is None:
			self.skipTest("requires Enigma2 executable")
		executable = EXECUTABLE.with_name("enigma2")
		env = os.environ.copy()
		env["E2EGL_TRIAL_ACTIVE"] = "1"
		env.pop("E2EGL_GUARDED_SINGLE_PASS", None)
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
			self.assertTrue(
				"main renderer is not connected; refusing trial" in result.stdout
				or "guarded supervised startup is unavailable" in result.stdout,
				result.stdout,
			)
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
			self.assertTrue(
				"main renderer is not connected; refusing trial" in result.stdout
				or "guarded supervised startup is unavailable" in result.stdout,
				result.stdout,
			)
			self.assertFalse((Path(state) / "confirmed").exists())
			self.assertFalse((Path(state) / "approve").exists())

	def test_supervised_selected_startup(self):
		if EXECUTABLE is None or FONT is None:
			self.skipTest("requires graphics test executable and font")
		for scenario in ("approve", "failure-before", "failure-after"):
			with self.subTest(scenario=scenario), tempfile.TemporaryDirectory() as state, tempfile.TemporaryFile(mode="w+t", encoding="utf-8", errors="replace") as log:
				root = Path(state)
				env = os.environ.copy()
				env.update({
					"E2EGL_SUPERVISOR_STATE_DIR": state,
					"E2EGL_TEST_NATIVE_WINDOW": "1",
					"E2EGL_TEST_SELECTED_STARTUP": scenario,
					"E2EGL_TEST_SELECTED_MARKER": str(root / "selected"),
					"E2EGL_TEST_FIRST_FRAME": str(root / "first-frame"),
					"E2EGL_TEST_AWAITING_APPROVAL": str(root / "awaiting-approval"),
					"E2EGL_TEST_TRIAL_CONTINUE": str(root / "continue"),
				})
				process = subprocess.Popen(
					[sys.executable, str(SUPERVISOR), "--manual-confirm", "--notify-approval",
						"30", str(EXECUTABLE), str(FONT)],
					env=env, stdout=log, stderr=subprocess.STDOUT,
				)
				try:
					self.wait_for(root / "selected", process)
					time.sleep(0.1)
					self.assertIsNone(process.poll(), "selected startup exited before first frame")
					self.assertFalse((root / "approve").exists())
					self.assertFalse((root / "confirmed").exists())
					(root / "first-frame").touch()
					if scenario != "failure-before":
						self.wait_for(root / "approve", process)
						self.wait_for(root / "awaiting-approval", process)
						self.assertFalse((root / "confirmed").exists())
						self.approve(root / "approve", process)
						self.wait_for(root / "confirmed", process)
						(root / "continue").touch()
					status = process.wait(timeout=45)
					log.seek(0)
					output = log.read()
					self.assertEqual(status, 0 if scenario == "approve" else 124, output)
					self.assertEqual((root / "confirmed").exists(), scenario != "failure-before")
					if env.get("E2EGL_TEST_RETAINED_SUPERVISED") == "1":
						self.assertIn("[EGL retained] selected with initialized simulated framebuffer", output)
						if scenario == "approve":
							self.assertIn("[EGL retained] isolated graphics teardown passed", output)
					if scenario != "failure-before":
						self.assertIn("[EGL selected] approved simulated teletext redraw passed", output)
					if scenario == "approve":
						self.assertIn("[EGL selected] stopped cleanly", output)
					elif scenario == "failure-before":
						self.assertIn("[EGL selected] failing before first frame", output)
						self.assertIn("Confirmation channel closed or invalid", output)
					else:
						self.assertIn("[EGL selected] failing after approval", output)
						self.assertIn("Child reported fatal or invalid trial event", output)
				except (AssertionError, subprocess.TimeoutExpired) as error:
					self.fail_with_trial_output(error, log)
				finally:
					if process.poll() is None:
						process.terminate()
						try:
							process.wait(timeout=5)
						except subprocess.TimeoutExpired:
							process.kill()
							process.wait()

	def test_supervised_graphics_readiness_and_revocation(self):
		if EXECUTABLE is None or FONT is None:
			self.skipTest("requires graphics test executable and font")
		for scenario in ("approve", "revoke", "resolution", "approved-resolution", "approved-closed", "approved-present-failure", "approved-stop-failure",
			"approved-local-stop-succeeded", "approved-local-stop-failed", "approved-local-stop-timeout",
			"cancel-ready", "approved-cancel"):
			with self.subTest(scenario=scenario), tempfile.TemporaryDirectory() as state, tempfile.TemporaryFile(mode="w+t", encoding="utf-8", errors="replace") as log:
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
				env.pop("E2EGL_TEST_TRIAL_HEARTBEAT", None)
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
						self.approve(approval, process)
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
				except (AssertionError, subprocess.TimeoutExpired) as error:
					self.fail_with_trial_output(error, log)
				finally:
					if process.poll() is None:
						process.terminate()
						try:
							process.wait(timeout=5)
						except subprocess.TimeoutExpired:
							process.kill()
							process.wait()

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_launcher_returns_to_simulated_framebuffer_after_graphics_stop_timeout(self):
		self.run_launcher_graphics_trial("local-timeout")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_launcher_returns_to_simulated_framebuffer_after_forced_graphics_stop(self):
		self.run_launcher_graphics_trial("fatal-unresponsive")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_launcher_recovers_after_fatal_event_with_main_thread_blocked(self):
		self.run_launcher_graphics_trial("stalled-main")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_graphics_heartbeat_keeps_healthy_trial_alive(self):
		self.run_launcher_graphics_trial("heartbeat-healthy")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_launcher_returns_to_simulated_framebuffer_after_heartbeat_stall(self):
		self.run_launcher_graphics_trial("heartbeat-stall")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_render_checked_heartbeat_keeps_healthy_trial_alive(self):
		self.run_launcher_graphics_trial("heartbeat-render-healthy")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_launcher_returns_to_simulated_framebuffer_after_render_stall(self):
		self.run_launcher_graphics_trial("heartbeat-render-stall")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_full_render_queue_recovers_before_heartbeat_deadline(self):
		self.run_launcher_graphics_trial("heartbeat-queue-recover")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_full_render_queue_expires_heartbeat_deadline(self):
		self.run_launcher_graphics_trial("heartbeat-queue-stall")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups")
	def test_launcher_retained_framebuffer_selection(self):
		for scenario in ("approve", "failure-before", "failure-after", "cleanup-pending", "unregister-pending",
			"startup-cleanup-pending", "startup-cleanup-timeout"):
			with self.subTest(scenario=scenario):
				self.run_launcher_graphics_trial("retained-" + scenario)

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups and file locking")
	def test_guarded_launcher_blocks_restart_after_startup_cleanup_timeout(self):
		self.run_launcher_graphics_trial("guarded-retained-startup-cleanup-timeout")

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups and file locking")
	def test_guarded_launcher_after_confirmed_selection(self):
		for scenario in ("approve", "failure-after", "cleanup-pending", "unregister-pending"):
			with self.subTest(scenario=scenario):
				self.run_launcher_graphics_trial("guarded-retained-" + scenario)

	@unittest.skipUnless(os.name == "posix", "requires POSIX process groups and file locking")
	def test_experimental_entry_with_retained_supervised_graphics(self):
		for scenario in ("approve", "failure-after", "startup-cleanup-timeout"):
			with self.subTest(scenario=scenario):
				self.run_launcher_graphics_trial("experimental-retained-" + scenario)

	def run_launcher_graphics_trial(self, scenario):
		if EXECUTABLE is None or FONT is None:
			self.skipTest("requires graphics test executable and font")
		experimental = scenario.startswith("experimental-")
		if experimental:
			scenario = scenario[len("experimental-"):]
		guarded = experimental or scenario.startswith("guarded-")
		failure_action = "internal framebuffer restart blocked" if guarded else "returning to framebuffer"
		if scenario.startswith("guarded-"):
			scenario = scenario[len("guarded-"):]
		with tempfile.TemporaryDirectory() as state, tempfile.TemporaryFile(mode="w+t", encoding="utf-8", errors="replace") as log:
			root = Path(state)
			guard_path = root / "guard"
			if guarded:
				guard.provision(guard_path)
			bindir = root / "bin"
			bindir.mkdir()
			supervisor = bindir / "egl_trial_supervisor.py"
			supervisor.write_text(
				'#!/bin/sh\nif [ "${TRIAL_TEST_SHORT_CONFIRM-0}" = 1 ]; then\n'
				'  [ "$1" = --manual-confirm ] && [ "$2" = --notify-approval ] && [ "$3" = 120 ] || exit 1\n'
				'  shift 3\n'
				'  exec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" --manual-confirm --notify-approval 10 "$@"\n'
				'fi\nif [ "${TRIAL_TEST_WATCHDOG-0}" = 1 ]; then\n'
				'  exec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" --heartbeat-timeout 2 "$@"\n'
				'fi\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" "$@"\n', encoding="utf-8",
			)
			supervisor.chmod(0o755)
			enigma = bindir / "enigma2"
			enigma.write_text(
				'#!/bin/sh\nif [ "${E2EGL_TRIAL_ACTIVE-unset}" = 1 ]; then\n'
				'  if [ "${TRIAL_TEST_IGNORE_TERM-0}" = 1 ]; then trap "" TERM; fi\n'
				'  exec "$TRIAL_TEST_EXECUTABLE" "$TRIAL_TEST_FONT"\n'
				'fi\nprintf "backend=framebuffer-simulated\\n"\n',
				encoding="utf-8",
			)
			enigma.chmod(0o755)
			request = root / "request"
			request.touch()
			env = os.environ.copy()
			env.pop("E2EGL_GUARDED_SINGLE_PASS", None)
			for key in ("E2EGL_TEST_STOP_SIGNAL_EXIT", "E2EGL_TEST_TRIAL_REVOKE", "E2EGL_TEST_TRIAL_RESOLUTION",
				"E2EGL_TEST_TRIAL_FATAL", "E2EGL_TEST_TRIAL_CLOSE", "E2EGL_TEST_TRIAL_PRESENT_FAILURE",
				"E2EGL_TEST_TRIAL_STOP_FAILURE", "E2EGL_TEST_TRIAL_HEARTBEAT", "E2EGL_TEST_RETAINED_SUPERVISED",
				"E2EGL_TEST_SELECTED_STARTUP", "E2EGL_TEST_SELECTED_MARKER", "E2EGL_TEST_FIRST_FRAME",
				"E2EGL_TEST_AWAITING_APPROVAL", "E2EGL_TEST_ISOLATED_INIT",
				"E2EGL_TEST_CLEANUP_PENDING", "E2EGL_TEST_CLEANUP_RETRY"):
				env.pop(key, None)
			env.update({
				"bindir": str(bindir), "sysconfdir": state, "EGL_TRIAL_RUNTIME": state,
				"EGL_TRIAL_REQUEST": str(request), "COREDUMP_ENABLED": "0", "GST_DIAGNOSTICS": "0",
				"FILE": "", "LIBS": "", "DEBUG_LVL": "3", "DEBUG_TIME": "2",
				"TRIAL_TEST_PYTHON": sys.executable, "TRIAL_TEST_SUPERVISOR": str(SUPERVISOR),
				"TRIAL_TEST_EXECUTABLE": str(EXECUTABLE), "TRIAL_TEST_FONT": str(FONT),
				"TRIAL_TEST_SHORT_CONFIRM": "1" if scenario == "retained-startup-cleanup-timeout" else "0",
				"E2EGL_TEST_NATIVE_WINDOW": "1", "E2EGL_TEST_TRIAL_CONTINUE": str(root / "continue"),
				"E2EGL_TEST_NOTIFY_APPROVAL": "1",
			})
			retained = scenario.startswith("retained-")
			if retained:
				env.pop("E2EGL_TEST_TRIAL_LOCAL_STOP", None)
				env.update({
					"E2EGL_TEST_RETAINED_SUPERVISED": "1",
					"E2EGL_TEST_SELECTED_STARTUP": scenario[len("retained-"):],
					"E2EGL_TEST_SELECTED_MARKER": str(root / "selected"),
					"E2EGL_TEST_FIRST_FRAME": str(root / "first-frame"),
					"E2EGL_TEST_AWAITING_APPROVAL": str(root / "awaiting-approval"),
					"E2EGL_TEST_CLEANUP_PENDING": str(root / "cleanup-pending"),
					"E2EGL_TEST_CLEANUP_RETRY": str(root / "cleanup-retry"),
					"TRIAL_TEST_IGNORE_TERM": "0",
					"TRIAL_TEST_WATCHDOG": "0",
				})
			elif scenario == "local-timeout":
				env["E2EGL_TEST_TRIAL_LOCAL_STOP"] = "timeout"
				env["TRIAL_TEST_IGNORE_TERM"] = "0"
				env["TRIAL_TEST_WATCHDOG"] = "0"
			elif scenario in ("heartbeat-healthy", "heartbeat-stall", "heartbeat-render-healthy", "heartbeat-render-stall",
				"heartbeat-queue-recover", "heartbeat-queue-stall"):
				env.pop("E2EGL_TEST_TRIAL_LOCAL_STOP", None)
				env["E2EGL_TEST_TRIAL_HEARTBEAT"] = scenario.split("-", 1)[1]
				env["TRIAL_TEST_IGNORE_TERM"] = "0"
				env["TRIAL_TEST_WATCHDOG"] = "1"
			else:
				env.pop("E2EGL_TEST_TRIAL_LOCAL_STOP", None)
				env["E2EGL_TEST_TRIAL_PRESENT_FAILURE"] = "1"
				env["TRIAL_TEST_IGNORE_TERM"] = "1"
				env["TRIAL_TEST_WATCHDOG"] = "0"
				if scenario == "stalled-main":
					env["E2EGL_TEST_TRIAL_LOCAL_STOP"] = "stalled-main"
			functions = "\n".join(launcher_function(name) for name in
				("prepare_egl_trial", "finish_egl_trial", "run_enigma", "egl_guard_allow_iteration"))
			if guarded:
				body = (
					launcher_loop_entry() +
					'prepare_egl_trial; [ -n "$EGL_TRIAL_DIR" ] || exit 1; '
					'(run_enigma); RET=$?; echo supervisor_status=$RET; finish_egl_trial; echo result=$RET; '
					'[ "$RET" -eq 3 ] || break; done'
				)
				entry = EXPERIMENTAL_START if experimental else GUARDED_LAUNCH
				command = [sys.executable, str(entry), str(guard_path), "--",
					"sh", "-c", functions + "\n" + body]
			else:
				body = (
					'prepare_egl_trial; [ -n "$EGL_TRIAL_DIR" ] || exit 1; '
					'(run_enigma); RET=$?; echo supervisor_status=$RET; finish_egl_trial; echo result=$RET; '
					'if [ "$RET" -eq 3 ]; then prepare_egl_trial; (run_enigma); fi'
				)
				command = ["sh", "-c", functions + "\n" + body]
			process = subprocess.Popen(
				command, env=env, stdout=log, stderr=subprocess.STDOUT, start_new_session=True,
			)
			try:
				deadline = time.monotonic() + 25
				while True:
					directories = list(root.glob("enigma2-egl-trial.*"))
					if directories:
						break
					self.assertIsNone(process.poll(), "launcher exited before creating trial state")
					self.assertLess(time.monotonic(), deadline, "timed out waiting for trial state")
					time.sleep(0.01)
				self.assertEqual(len(directories), 1)
				trial = directories[0]
				approval = trial / "approve"
				startup_pending = scenario in ("retained-startup-cleanup-pending", "retained-startup-cleanup-timeout")
				if retained and not startup_pending:
					self.wait_for(root / "selected", process)
					self.assertFalse(approval.exists())
					self.assertFalse((trial / "confirmed").exists())
					if guarded:
						self.assertEqual((guard_path / "state").read_bytes(), b"ARMED\n")
						with self.assertRaises(BlockingIOError):
							with guard.locked_guard(guard_path):
								pass
					(root / "first-frame").touch()
				if scenario != "retained-failure-before" and not startup_pending:
					self.wait_for(approval, process)
					self.assertTrue(stat.S_ISFIFO(approval.stat().st_mode))
					if retained:
						self.wait_for(root / "awaiting-approval", process)
					self.approve(approval, process)
					self.wait_for(trial / "confirmed", process)
					(root / "continue").touch()
				if startup_pending or scenario in ("retained-cleanup-pending", "retained-unregister-pending"):
					self.wait_for(root / "cleanup-pending", process)
					self.assertIsNone(process.poll(), "launcher exited while shutdown was pending")
					if startup_pending:
						self.assertFalse((root / "selected").exists())
						self.assertFalse(approval.exists())
						self.assertFalse((trial / "confirmed").exists())
					if guarded:
						self.assertEqual((guard_path / "state").read_bytes(), b"ARMED\n")
						with self.assertRaises(BlockingIOError):
							with guard.locked_guard(guard_path):
								pass
					log.seek(0)
					pending_output = log.read()
					self.assertNotIn("supervisor_status=", pending_output)
					self.assertNotIn("backend=framebuffer-simulated", pending_output)
					if scenario != "retained-startup-cleanup-timeout":
						(root / "cleanup-retry").touch()
				status = process.wait(timeout=45)
				log.seek(0)
				output = log.read()
				guarded_failure = guarded and scenario in ("retained-failure-after", "retained-startup-cleanup-timeout")
				self.assertEqual(status, 125 if guarded_failure else 0, output)
				if scenario != "retained-failure-before" and not startup_pending:
					self.assertIn("Manual confirmation received", output)
				if not retained:
					self.assertIn("[EGL test] supervisor approval received", output)
				if startup_pending:
					pending = "[EGL retained] startup cleanup pending; waiting for retry"
					completed = "[EGL retained] startup cleanup retry completed; release unconfirmed"
					self.assertIn(pending, output)
					self.assertNotIn("Manual confirmation received", output)
					self.assertIn("supervisor_status=124", output)
					self.assertIn("EGL trial not confirmed; " + failure_action, output)
					if scenario == "retained-startup-cleanup-timeout":
						self.assertNotIn(completed, output)
						self.assertIn("Confirmation timed out", output)
						self.assertLess(output.index(pending), output.index("Confirmation timed out"))
					else:
						self.assertIn(completed, output)
						self.assertIn("Confirmation channel closed or invalid", output)
						self.assertLess(output.index(pending), output.index(completed))
						self.assertLess(output.index(completed), output.index("supervisor_status=124"))
				elif retained:
					self.assertIn("[EGL retained] selected with initialized simulated framebuffer", output)
					if scenario in ("retained-approve", "retained-cleanup-pending", "retained-unregister-pending"):
						self.assertIn("[EGL retained] isolated graphics teardown passed", output)
						self.assertIn("supervisor_status=0", output)
						if scenario != "retained-approve":
							stage = "cleanup" if scenario == "retained-cleanup-pending" else "unregister"
							pending = "[EGL retained] %s pending; waiting for retry" % stage
							completed = "[EGL retained] %s retry completed" % stage
							self.assertIn(pending, output)
							self.assertIn(completed, output)
							self.assertLess(output.index(pending), output.index(completed))
							self.assertLess(output.index(completed), output.index("supervisor_status=0"))
					else:
						self.assertIn("supervisor_status=124", output)
						if scenario == "retained-failure-before":
							self.assertIn("[EGL selected] failing before first frame", output)
							self.assertIn("Confirmation channel closed or invalid", output)
							self.assertIn("EGL trial not confirmed; " + failure_action, output)
						else:
							self.assertIn("[EGL selected] failing after approval", output)
							self.assertIn("Child reported fatal or invalid trial event", output)
							self.assertIn("EGL trial failed after confirmation; " + failure_action, output)
				elif scenario == "local-timeout":
					self.assertIn("[EGL test] supervised local stop timeout", output)
					self.assertIn("supervisor_status=125", output)
					self.assertIn("failed with status 125; " + failure_action, output)
					self.assertLess(output.index("[EGL test] supervised local stop timeout"), output.index("supervisor_status=125"))
				elif scenario.startswith("heartbeat-"):
					self.assertIn("[EGL test] main-loop heartbeats sent before " + scenario.split("-", 1)[1], output)
					self.assertNotIn("Child reported fatal or invalid trial event", output)
					if scenario in ("heartbeat-stall", "heartbeat-render-stall", "heartbeat-queue-stall"):
						self.assertIn("Child heartbeat timed out", output)
						self.assertIn("supervisor_status=124", output)
						self.assertIn("EGL trial failed after confirmation; " + failure_action, output)
						marker = "main-loop heartbeats sent before " + scenario.split("-", 1)[1]
						self.assertLess(output.index(marker), output.index("Child heartbeat timed out"))
						if scenario == "heartbeat-render-stall":
							self.assertIn("main loop active without render probe for 500ms", output)
							self.assertLess(output.index(marker), output.index("main loop active without render probe"))
							self.assertLess(output.index("main loop active without render probe"), output.index("Child heartbeat timed out"))
					else:
						self.assertNotIn("Child heartbeat timed out", output)
						self.assertIn("supervisor_status=0", output)
					if scenario in ("heartbeat-queue-recover", "heartbeat-queue-stall"):
						self.assertIn("render queue filled to capacity", output)
						self.assertIn("full render queue; main loop active for 500ms", output)
						self.assertLess(output.index("render queue filled to capacity"), output.index("full render queue; main loop active"))
						if scenario == "heartbeat-queue-recover":
							self.assertIn("heartbeats resumed after queue recovery", output)
							self.assertLess(output.index("full render queue; main loop active"), output.index("heartbeats resumed after queue recovery"))
						else:
							self.assertLess(output.index("full render queue; main loop active"), output.index("Child heartbeat timed out"))
				else:
					self.assertIn("Child reported fatal or invalid trial event", output)
					self.assertIn("Child did not stop after SIGTERM; sending SIGKILL", output)
					self.assertIn("supervisor_status=124", output)
					self.assertIn("EGL trial failed after confirmation; " + failure_action, output)
					self.assertLess(output.index("Child reported fatal or invalid trial event"), output.index("sending SIGKILL"))
					self.assertLess(output.index("sending SIGKILL"), output.index("supervisor_status=124"))
					if scenario == "stalled-main":
						self.assertIn("[EGL test] main thread entering blocked wait", output)
						self.assertLess(output.index("[EGL test] main thread entering blocked wait"),
							output.index("Child reported fatal or invalid trial event"))
				if guarded:
					if guarded_failure:
						self.assertIn("result=3", output)
						self.assertIn("Guarded experimental session cannot restart internally", output)
						self.assertLess(output.index("result=3"), output.index("cannot restart internally"))
					else:
						self.assertIn("result=0", output)
						self.assertNotIn("Guarded experimental session cannot restart internally", output)
					self.assertNotIn("backend=framebuffer-simulated", output)
					with guard.locked_guard(guard_path) as lock:
						self.assertTrue(lock.is_armed())
					retry = subprocess.run(
						[sys.executable, str(entry), str(guard_path), "--",
							"sh", "-c", 'echo backend=framebuffer-simulated'],
						env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
						text=True, timeout=5,
					)
					self.assertEqual(retry.returncode, 125, retry.stdout)
					self.assertIn("guard is armed", retry.stdout)
					self.assertNotIn("backend=framebuffer-simulated", retry.stdout)
				elif scenario in ("heartbeat-healthy", "heartbeat-render-healthy", "heartbeat-queue-recover",
					"retained-approve", "retained-cleanup-pending", "retained-unregister-pending"):
					self.assertIn("result=0", output)
					self.assertNotIn("backend=framebuffer-simulated", output)
				else:
					self.assertIn("result=3", output)
					self.assertEqual(output.count("backend=framebuffer-simulated"), 1, output)
					self.assertLess(output.index("result=3"), output.index("backend=framebuffer-simulated"))
				self.assertFalse(request.exists())
				self.assertFalse(list(root.glob("enigma2-egl-trial.*")))
			except (AssertionError, subprocess.TimeoutExpired) as error:
				log.seek(0)
				self.fail("%s\nTrial output:\n%s" % (error, log.read()))
			finally:
				if process.poll() is None:
					os.killpg(process.pid, signal.SIGKILL)
					process.wait(timeout=5)


if __name__ == "__main__":
	if len(sys.argv) != 3:
		raise SystemExit("usage: test_egl_trial_graphics.py EXECUTABLE FONT")
	EXECUTABLE = Path(sys.argv[1]).resolve()
	FONT = Path(sys.argv[2]).resolve()
	unittest.main(argv=[sys.argv[0]])
