import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import time
import unittest


LAUNCHER = Path(__file__).resolve().parents[1] / "tools" / "enigma2.sh.in"
SUPERVISOR = LAUNCHER.parent / "egl_trial_supervisor.py"
GUARDED_LAUNCH = LAUNCHER.parent / "egl_trial_guarded_launch.py"
if os.name == "posix":
	sys.path.insert(0, str(LAUNCHER.parent))
	import egl_trial_guard as guard


def launcher_function(name):
	source = LAUNCHER.read_text(encoding="utf-8")
	match = re.search(r"^" + re.escape(name) + r"\(\) \{\n.*?^\}", source, re.MULTILINE | re.DOTALL)
	if not match:
		raise ValueError("launcher function not found: " + name)
	return match.group().replace("@bindir@", "$bindir").replace("@sysconfdir@", "$sysconfdir")


def launcher_backdrop():
	source = LAUNCHER.read_text(encoding="utf-8")
	match = re.search(r"^# Show backdrop on enigma2 start\.\nif .*?^fi$", source, re.MULTILINE | re.DOTALL)
	if not match:
		raise ValueError("launcher backdrop block not found")
	return match.group().replace("@bindir@", "$bindir").replace("@datadir@", "$datadir")


def launcher_loop_entry():
	source = LAUNCHER.read_text(encoding="utf-8")
	match = re.search(r"^EGL_GUARDED_ITERATION=0\nwhile : ; do\n(.*?)\t# Hook", source, re.MULTILINE | re.DOTALL)
	if not match or "egl_guard_allow_iteration || exit 125" not in match.group(1):
		raise ValueError("guarded launcher loop entry not found")
	return match.group()[:-len("\t# Hook")]


def launcher_micom_entry():
	source = LAUNCHER.read_text(encoding="utf-8")
	match = re.search(r'^\t\t44\)\n.*?(?=^\t\t\t"@libdir@/enigma2/python/Plugins/SystemPlugins/MICOMUpgrade/bin/fbclear")',
		source, re.MULTILINE | re.DOTALL)
	if not match:
		raise ValueError("launcher MICOM case entry not found")
	return match.group()


@unittest.skipUnless(os.name == "posix", "requires POSIX shell")
class EglTrialLauncherTest(unittest.TestCase):
	def setUp(self):
		self.temp = tempfile.TemporaryDirectory()
		self.addCleanup(self.temp.cleanup)
		self.root = Path(self.temp.name)
		self.bin = self.root / "bin"
		self.bin.mkdir()
		self.request = self.root / "request"
		self.make_executable("enigma2", "#!/bin/sh\nprintf 'backend=%s\\n' \"${E2EGL_TRIAL_ACTIVE-unset}\"\n")

	def make_executable(self, name, content):
		path = self.bin / name
		path.write_text(content, encoding="utf-8")
		path.chmod(0o755)
		return path

	def run_launcher(self, body, timeout=5):
		functions = "\n".join(launcher_function(name) for name in ("prepare_egl_trial", "finish_egl_trial", "run_enigma"))
		env = os.environ.copy()
		env.update({
			"bindir": str(self.bin),
			"sysconfdir": str(self.root),
			"EGL_TRIAL_RUNTIME": str(self.root),
			"EGL_TRIAL_REQUEST": str(self.request),
			"E2EGL_TRIAL_ACTIVE": "1",
			"COREDUMP_ENABLED": "0",
			"GST_DIAGNOSTICS": "0",
			"FILE": "",
			"LIBS": "",
			"DEBUG_LVL": "3",
			"DEBUG_TIME": "2",
			"TRIAL_TEST_PYTHON": sys.executable,
			"TRIAL_TEST_SUPERVISOR": str(SUPERVISOR),
		})
		return subprocess.run(["sh", "-c", functions + "\n" + body], env=env, capture_output=True, text=True, timeout=timeout)

	def test_default_start_cannot_inherit_trial_mode(self):
		result = self.run_launcher("prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET")
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("backend=unset", result.stdout)
		self.assertIn("result=0", result.stdout)

	def test_direct_start_ignores_stale_trial_request(self):
		self.make_executable("egl_trial_supervisor.py", "#!/bin/sh\nexit 77\n")
		self.request.touch()
		result = self.run_launcher(
			"export E2EGL_DIRECT=1; prepare_egl_trial; (run_enigma); "
			'RET=$?; finish_egl_trial; echo result=$RET'
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("backend=unset", result.stdout)
		self.assertIn("result=0", result.stdout)
		self.assertTrue(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_unconfirmed_trial_restarts_without_repeating_request(self):
		self.make_executable("egl_trial_supervisor.py", "#!/bin/sh\nprintf 'trial=%s\\n' \"$E2EGL_TRIAL_ACTIVE\"\nexit 124\n")
		self.request.touch()
		result = self.run_launcher(
			"prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET; "
			"prepare_egl_trial; (run_enigma)"
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("trial=1", result.stdout)
		self.assertIn("result=3", result.stdout)
		self.assertIn("backend=unset", result.stdout)
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_confirmed_trial_preserves_exit_code_and_cleans_state(self):
		self.make_executable("egl_trial_supervisor.py", "#!/bin/sh\n: > \"$E2EGL_SUPERVISOR_STATE_DIR/confirmed\"\nexit 2\n")
		self.request.touch()
		result = self.run_launcher("prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET")
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("result=2", result.stdout)
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_unconfirmed_service_stop_does_not_restart(self):
		self.make_executable("egl_trial_supervisor.py", "#!/bin/sh\nexit 143\n")
		self.request.touch()
		result = self.run_launcher("prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET")
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("result=143", result.stdout)
		self.assertIn("stopped before confirmation", result.stderr)
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_confirmed_trial_crash_restarts_in_framebuffer(self):
		self.make_executable("egl_trial_supervisor.py", "#!/bin/sh\n: > \"$E2EGL_SUPERVISOR_STATE_DIR/confirmed\"\nexit 139\n")
		self.request.touch()
		result = self.run_launcher("prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET")
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("exited unexpectedly", result.stderr)
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_failed_supervisor_cannot_confirm_with_stale_marker(self):
		self.make_executable("egl_trial_supervisor.py", "#!/bin/sh\n: > \"$E2EGL_SUPERVISOR_STATE_DIR/confirmed\"\nexit 125\n")
		self.request.touch()
		result = self.run_launcher(
			"prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET; "
			"prepare_egl_trial; (run_enigma)"
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("backend=unset", result.stdout)
		self.assertIn("failed with status 125; returning to framebuffer", result.stderr)
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_missing_supervisor_falls_back_and_consumes_request(self):
		self.request.touch()
		result = self.run_launcher("prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET")
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("backend=unset", result.stdout)
		self.assertIn("supervisor is unavailable", result.stderr)
		self.assertFalse(self.request.exists())

	def test_guarded_start_refuses_framebuffer_without_prepared_trial(self):
		for request in (False, True):
			with self.subTest(request=request):
				if request:
					self.request.touch()
				result = self.run_launcher(
					"E2EGL_GUARDED_SINGLE_PASS=1; prepare_egl_trial; (run_enigma); echo result=$?"
				)
				self.assertEqual(result.returncode, 0, result.stderr)
				self.assertIn("result=125", result.stdout)
				self.assertIn("framebuffer refused", result.stderr)
				self.assertNotIn("backend=", result.stdout)
				self.assertFalse(self.request.exists())

	def test_guarded_trial_failure_reports_blocked_internal_restart(self):
		self.make_executable("egl_trial_supervisor.py", "#!/bin/sh\nexit 125\n")
		self.request.touch()
		result = self.run_launcher(
			"E2EGL_GUARDED_SINGLE_PASS=1; prepare_egl_trial; "
			"(run_enigma); RET=$?; finish_egl_trial; echo result=$RET"
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("internal framebuffer restart blocked", result.stderr)
		self.assertNotIn("returning to framebuffer", result.stderr)

	def test_guarded_start_skips_pre_start_hooks(self):
		self.make_executable("enigma2_pre_start.sh", '#!/bin/sh\nprintf "first\\n" >> "$sysconfdir/events"\n')
		self.make_executable("enigma2_pre_start_ciplus.sh", '#!/bin/sh\nprintf "second\\n" >> "$sysconfdir/events"\n')
		events = self.root / "events"
		env = os.environ.copy()
		env.update({"bindir": str(self.bin), "sysconfdir": str(self.root)})
		for mode in ("1", "0"):
			with self.subTest(mode=mode):
				env["E2EGL_GUARDED_SINGLE_PASS"] = mode
				result = subprocess.run(
					["sh", "-c", launcher_function("run_pre_start_hooks") + "\nrun_pre_start_hooks"],
					env=env, capture_output=True, text=True, timeout=5,
				)
				self.assertEqual(result.returncode, 0, result.stderr)
				if mode == "1":
					self.assertFalse(events.exists())
				else:
					self.assertEqual(events.read_text().splitlines(), ["first", "second"])

	def test_consumed_request_cannot_be_bootlogo_safety_policy(self):
		self.make_executable(
			"egl_trial_supervisor.py",
			'#!/bin/sh\n: > "$sysconfdir/trial-started"\n: > "$E2EGL_SUPERVISOR_STATE_DIR/confirmed"\n',
		)
		path = self.root / "guard"
		guard.provision(path)
		self.request.touch()
		env = os.environ.copy()
		env.update({
			"bindir": str(self.bin), "sysconfdir": str(self.root),
			"EGL_TRIAL_RUNTIME": str(self.root), "EGL_TRIAL_REQUEST": str(self.request),
			"COREDUMP_ENABLED": "0", "GST_DIAGNOSTICS": "0", "FILE": "", "LIBS": "",
			"DEBUG_LVL": "3", "DEBUG_TIME": "2",
		})
		boot = 'if [ -f "$EGL_TRIAL_REQUEST" ]; then echo bootlogo-skipped; else : > "$sysconfdir/bootlogo-started"; fi'
		functions = "\n".join(launcher_function(name) for name in ("prepare_egl_trial", "finish_egl_trial", "run_enigma"))
		session = functions + "\nprepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; exit \"$RET\""
		command = [sys.executable, str(GUARDED_LAUNCH), str(path), "--", "sh", "-c", session]

		result = subprocess.run(["sh", "-c", boot], env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("bootlogo-skipped", result.stdout)
		result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertTrue((self.root / "trial-started").exists())
		self.assertFalse(self.request.exists())
		self.assertEqual((path / "state").read_bytes(), b"ARMED\n")

		result = subprocess.run(["sh", "-c", boot], env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertTrue((self.root / "bootlogo-started").exists())
		result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)

	@unittest.skipUnless(os.name == "posix", "requires POSIX descriptor passing")
	def test_real_supervisor_confirms_one_session(self):
		self.make_executable("egl_trial_supervisor.py", '#!/bin/sh\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" "$@"\n')
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\nimport os,select,time\n"
			"assert os.environ['E2EGL_TRIAL_ACTIVE'] == '1'\n"
			"fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
			"os.write(fd, b'\\x01')\n"
			"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
			"assert not select.select([fd], [], [], 0)[0]\n"
			"open(os.path.join(os.environ['sysconfdir'], 'approval-checked'), 'w').close()\n"
			"deadline = time.monotonic() + 4\n"
			"done = os.path.join(os.environ['sysconfdir'], 'operator-done')\n"
			"while not os.path.exists(done) and time.monotonic() < deadline: time.sleep(0.01)\n"
			"assert os.path.exists(done)\n"
			"assert os.read(fd, 1) == b'\\x05'\n"
			"print('approval-received', flush=True)\n"
			"os.write(fd, b'\\x03')\n",
		)
		self.request.touch()
		result = self.run_launcher(
			"prepare_egl_trial; "
			"(i=0; while [ ! -p \"$EGL_TRIAL_DIR/approve\" ] || [ ! -f \"$sysconfdir/approval-checked\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			"[ ! -e \"$EGL_TRIAL_DIR/confirmed\" ] || exit 1; "
			"printf '\\001' > \"$EGL_TRIAL_DIR/approve\"; "
			"i=0; while [ ! -f \"$EGL_TRIAL_DIR/confirmed\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			": > \"$sysconfdir/operator-done\") & operator=$!; "
			"(run_enigma); RET=$?; wait \"$operator\" || echo operator-failed; "
			"finish_egl_trial; echo result=$RET",
			timeout=8,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("result=0", result.stdout)
		self.assertIn("approval-received", result.stdout)
		self.assertNotIn("operator-failed", result.stdout)
		self.assertIn("Manual confirmation received", result.stderr)
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	@unittest.skipUnless(os.name == "posix", "requires POSIX descriptor passing")
	def test_real_supervisor_restarts_after_confirmation_channel_closes(self):
		self.make_executable("egl_trial_supervisor.py", '#!/bin/sh\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" "$@"\n')
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\nimport os,time\n"
			"os.close(int(os.environ['E2EGL_CONFIRM_FD']))\n"
			"time.sleep(20)\n",
		)
		self.request.touch()
		result = self.run_launcher("prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET")
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("returning to framebuffer", result.stderr)
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_guarded_wrapper_blocks_restart_after_supervisor_is_killed(self):
		self.run_guarded_supervisor_loss(approved=True)

	def test_guarded_wrapper_blocks_restart_before_manual_approval(self):
		self.run_guarded_supervisor_loss(approved=False)

	def test_removed_single_pass_flag_allows_internal_launcher_restart(self):
		self.run_guarded_supervisor_loss(approved=True, internal_restart=True)

	def test_single_pass_blocks_internal_restart_after_approval(self):
		self.run_guarded_supervisor_loss(approved=True, internal_restart=True, single_pass=True)

	def test_single_pass_blocks_internal_restart_before_approval(self):
		self.run_guarded_supervisor_loss(approved=False, internal_restart=True, single_pass=True)

	def test_wrapper_death_keeps_single_pass_before_approval(self):
		self.run_guarded_supervisor_loss(approved=False, internal_restart=True, single_pass=True, wrapper_loss=True)

	def test_wrapper_death_keeps_single_pass_after_approval(self):
		self.run_guarded_supervisor_loss(approved=True, internal_restart=True, single_pass=True, wrapper_loss=True)

	def test_unguarded_respawn_bypasses_armed_guard_before_approval(self):
		self.run_guarded_supervisor_loss(approved=False, internal_restart=True, single_pass=True, wrapper_loss=True, unguarded_respawn=True)

	def test_unguarded_respawn_bypasses_armed_guard_after_approval(self):
		self.run_guarded_supervisor_loss(approved=True, internal_restart=True, single_pass=True, wrapper_loss=True, unguarded_respawn=True)

	def test_normal_launcher_loop_allows_multiple_iterations(self):
		shell = (
			"unset E2EGL_GUARDED_SINGLE_PASS\n" + launcher_function("egl_guard_allow_iteration") + "\n"
			+ launcher_loop_entry() + 'echo iteration; [ "$EGL_GUARDED_ITERATION" = 1 ] || exit 1; '
			'i=$((${i:-0} + 1)); [ "$i" -lt 2 ] || break; done'
		)
		result = subprocess.run(["sh", "-c", shell], capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(result.stdout.splitlines(), ["iteration", "iteration"])

	def test_guarded_micom_graphics_blocked_before_case_actions(self):
		shell = 'case 44 in\n' + launcher_micom_entry() + 'echo simulated-micom-graphics\n;;\nesac'
		env = os.environ.copy()
		env["E2EGL_GUARDED_SINGLE_PASS"] = "1"
		result = subprocess.run(["sh", "-c", shell], env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("cannot start MICOM upgrade graphics", result.stderr)
		self.assertNotIn("simulated-micom-graphics", result.stdout)
		env.pop("E2EGL_GUARDED_SINGLE_PASS")
		result = subprocess.run(["sh", "-c", shell], env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("simulated-micom-graphics", result.stdout)

	def test_backdrop_is_skipped_only_in_guarded_single_pass(self):
		self.make_executable("showiframe", '#!/bin/sh\nprintf "backdrop\\n" >> "$sysconfdir/events"\n')
		data = self.root / "share" / "enigma2"
		data.mkdir(parents=True)
		(data / "backdrop.mvi").touch()
		events = self.root / "events"
		env = os.environ.copy()
		env.update({"bindir": str(self.bin), "sysconfdir": str(self.root), "datadir": str(data.parent)})
		for value, expected in ((None, True), ("0", True), ("1", False)):
			with self.subTest(value=value):
				env.pop("E2EGL_GUARDED_SINGLE_PASS", None)
				if value is not None:
					env["E2EGL_GUARDED_SINGLE_PASS"] = value
				result = subprocess.run(["sh", "-c", launcher_backdrop()], env=env, capture_output=True, text=True, timeout=5)
				self.assertEqual(result.returncode, 0, result.stderr)
				self.assertEqual(events.exists(), expected)
				if events.exists():
					events.unlink()

	def test_guarded_wrapper_blocks_backdrop_and_gui_before_start(self):
		self.make_executable(
			"showiframe",
			'#!/bin/sh\n[ "$(cat "$guard_state")" = ARMED ] || exit 71\n'
			'printf "backdrop\\n" >> "$sysconfdir/events"\n',
		)
		self.make_executable("enigma2", '#!/bin/sh\nprintf "enigma\\n" >> "$sysconfdir/events"\n')
		self.make_executable("egl_trial_supervisor.py", '#!/bin/sh\nexec "$4"\n')
		data = self.root / "share" / "enigma2"
		data.mkdir(parents=True)
		(data / "backdrop.mvi").touch()
		events = self.root / "events"
		shell = launcher_backdrop() + "\n" + launcher_function("run_enigma") + "\n(run_enigma)"
		env = os.environ.copy()
		env.update({
			"bindir": str(self.bin), "sysconfdir": str(self.root), "datadir": str(data.parent),
			"EGL_TRIAL_DIR": str(self.root), "COREDUMP_ENABLED": "0", "GST_DIAGNOSTICS": "0",
			"FILE": "", "LIBS": "", "DEBUG_LVL": "3", "DEBUG_TIME": "2",
		})

		def start(path):
			start_env = env.copy()
			start_env["guard_state"] = str(path / "state")
			return subprocess.run(
				[sys.executable, str(GUARDED_LAUNCH), str(path), "--", "sh", "-c", shell],
				env=start_env, capture_output=True, text=True, timeout=5,
			)

		path = self.root / "guard"
		guard.provision(path)
		result = start(path)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["enigma"])
		events.unlink()
		result = start(path)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)
		self.assertFalse(events.exists())

		for state in ("invalid", "missing", "busy"):
			with self.subTest(state=state):
				path = self.root / ("guard-" + state)
				guard.provision(path)
				if state == "invalid":
					(path / "state").write_text("invalid\n", encoding="ascii")
				elif state == "missing":
					(path / "state").unlink()
				if state == "busy":
					with guard.locked_guard(path):
						result = start(path)
				else:
					result = start(path)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("[EGL guard wrapper] Cannot start or wait:", result.stderr)
				self.assertFalse(events.exists())

	def test_simulated_init_always_retries_protected_entry(self):
		self.make_executable("showiframe", '#!/bin/sh\nprintf "backdrop\\n" >> "$sysconfdir/events"\n')
		self.make_executable("egl_trial_supervisor.py", '#!/bin/sh\nexec "$4"\n')
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\n"
			"from pathlib import Path\n"
			"import os,time\n"
			"root = Path(os.environ['sysconfdir'])\n"
			"with (root / 'events').open('a') as events: events.write('gui\\n')\n"
			"(root / 'child-pid').write_text(str(os.getpid()))\n"
			"(root / 'child-started').touch()\n"
			"deadline = time.monotonic() + 30\n"
			"while root.exists() and not (root / 'stop-child').exists() and time.monotonic() < deadline:\n"
			" if (root / 'probe-child').exists(): (root / 'child-active').touch()\n"
			" time.sleep(0.01)\n"
			"if root.exists(): (root / 'child-ended').touch()\n",
		)
		data = self.root / "share" / "enigma2"
		data.mkdir(parents=True)
		(data / "backdrop.mvi").touch()
		path = self.root / "guard"
		guard.provision(path)
		launcher = launcher_backdrop() + "\n" + launcher_function("run_enigma") + "\n(run_enigma)"
		init = (
			'i=0; while [ "$i" -lt 3 ]; do '
			'"$TRIAL_TEST_PYTHON" "$TRIAL_TEST_WRAPPER" "$TRIAL_TEST_GUARD" -- sh -c "$TRIAL_TEST_LAUNCHER" & '
			'pid=$!; if [ "$i" -eq 0 ]; then printf "%s\\n" "$pid" > "$SIM_FIRST_PID"; fi; '
			'wait "$pid"; status=$?; printf "%s\\n" "$status" >> "$SIM_STATUS"; '
			'i=$((i + 1)); done; exit "$status"'
		)
		env = os.environ.copy()
		env.update({
			"bindir": str(self.bin), "sysconfdir": str(self.root), "datadir": str(data.parent),
			"EGL_TRIAL_DIR": str(self.root), "COREDUMP_ENABLED": "0", "GST_DIAGNOSTICS": "0",
			"FILE": "", "LIBS": "", "DEBUG_LVL": "3", "DEBUG_TIME": "2",
			"TRIAL_TEST_PYTHON": sys.executable, "TRIAL_TEST_WRAPPER": str(GUARDED_LAUNCH),
			"TRIAL_TEST_GUARD": str(path), "TRIAL_TEST_LAUNCHER": launcher,
			"SIM_FIRST_PID": str(self.root / "wrapper-pid"), "SIM_STATUS": str(self.root / "statuses"),
		})
		process = None
		with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			try:
				process = subprocess.Popen(
					["sh", "-c", init], env=env, stdout=log, stderr=subprocess.STDOUT, start_new_session=True,
				)
				deadline = time.monotonic() + 8
				pid_file = self.root / "wrapper-pid"
				while not (self.root / "child-started").exists() or not pid_file.exists() or not pid_file.read_text().strip():
					self.assertIsNone(process.poll(), "simulated init exited before graphics started")
					self.assertLess(time.monotonic(), deadline, "simulated graphics did not start")
					time.sleep(0.01)
				wrapper_pid = int(pid_file.read_text())
				self.assertEqual(os.getpgid(wrapper_pid), process.pid)
				os.kill(wrapper_pid, signal.SIGKILL)
				self.assertEqual(process.wait(timeout=8), 125)
				self.assertEqual((self.root / "statuses").read_text().splitlines(), ["137", "125", "125"])
				(self.root / "probe-child").touch()
				deadline = time.monotonic() + 5
				while not (self.root / "child-active").exists():
					self.assertLess(time.monotonic(), deadline, "orphaned child did not respond")
					time.sleep(0.01)
				self.assertEqual((self.root / "events").read_text().splitlines(), ["gui"])
				self.assertEqual((path / "state").read_bytes(), b"ARMED\n")
				log.seek(0)
				self.assertEqual(log.read().count("guard is armed"), 2)

				missing_env = env.copy()
				missing_env["TRIAL_TEST_WRAPPER"] = str(self.root / "missing-wrapper.py")
				missing_env["SIM_FIRST_PID"] = str(self.root / "missing-pid")
				missing_env["SIM_STATUS"] = str(self.root / "missing-statuses")
				result = subprocess.run(["sh", "-c", init], env=missing_env, capture_output=True, text=True, timeout=8)
				self.assertEqual(result.returncode, 2, result.stderr)
				self.assertEqual((self.root / "missing-statuses").read_text().splitlines(), ["2", "2", "2"])
				self.assertIn("missing-wrapper.py", result.stderr)
				self.assertEqual((self.root / "events").read_text().splitlines(), ["gui"])
			finally:
				(self.root / "stop-child").touch()
				if process is not None and process.poll() is None:
					os.killpg(process.pid, signal.SIGKILL)
					process.wait(timeout=5)
				if (self.root / "child-started").exists():
					deadline = time.monotonic() + 5
					while not (self.root / "child-ended").exists() and time.monotonic() < deadline:
						time.sleep(0.01)
					if not (self.root / "child-ended").exists():
						child_pid = int((self.root / "child-pid").read_text())
						try:
							if os.getpgid(child_pid) == process.pid:
								os.kill(child_pid, signal.SIGKILL)
						except ProcessLookupError:
							pass

	def test_unguarded_boot_graphics_bypasses_protected_init(self):
		path = self.root / "guard"
		guard.provision(path)
		with guard.locked_guard(path) as lock:
			lock.arm()
		boot = self.make_executable(
			"boot-graphics",
			"#!/usr/bin/env python3\n"
			"from pathlib import Path\n"
			"import os,time\n"
			"root = Path(os.environ['sysconfdir'])\n"
			"if os.fork(): os._exit(0)\n"
			"(root / 'boot-child-pid').write_text(str(os.getpid()))\n"
			"(root / 'boot-graphics-started').touch()\n"
			"deadline = time.monotonic() + 20\n"
			"while root.exists() and not (root / 'stop-boot-child').exists() and time.monotonic() < deadline:\n"
			" if (root / 'probe-boot-child').exists(): (root / 'boot-child-active').touch()\n"
			" time.sleep(0.01)\n"
			"if root.exists(): (root / 'boot-child-ended').touch()\n",
		)
		env = os.environ.copy()
		env["sysconfdir"] = str(self.root)
		process = None
		with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			try:
				process = subprocess.Popen([str(boot)], env=env, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
				self.assertEqual(process.wait(timeout=5), 0)
				deadline = time.monotonic() + 5
				while not (self.root / "boot-graphics-started").exists():
					self.assertLess(time.monotonic(), deadline, "simulated boot graphics did not start")
					time.sleep(0.01)
				(self.root / "probe-boot-child").touch()
				deadline = time.monotonic() + 5
				while not (self.root / "boot-child-active").exists():
					self.assertLess(time.monotonic(), deadline, "simulated boot child did not respond")
					time.sleep(0.01)
				result = subprocess.run(
					[sys.executable, str(GUARDED_LAUNCH), str(path), "--", "sh", "-c", ': > "$sysconfdir/gui-started"'],
					env=env, capture_output=True, text=True, timeout=5,
				)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("guard is armed", result.stderr)
				self.assertFalse((self.root / "gui-started").exists())
				self.assertEqual((path / "state").read_bytes(), b"ARMED\n")
				(self.root / "boot-child-active").unlink()
				deadline = time.monotonic() + 5
				while not (self.root / "boot-child-active").exists():
					self.assertLess(time.monotonic(), deadline, "boot child stopped responding after init was blocked")
					time.sleep(0.01)
			finally:
				(self.root / "stop-boot-child").touch()
				if process is not None and process.poll() is None:
					os.killpg(process.pid, signal.SIGKILL)
					process.wait(timeout=5)
				if (self.root / "boot-graphics-started").exists():
					deadline = time.monotonic() + 5
					while not (self.root / "boot-child-ended").exists() and time.monotonic() < deadline:
						time.sleep(0.01)
					if not (self.root / "boot-child-ended").exists():
						child_pid = int((self.root / "boot-child-pid").read_text())
						try:
							if os.getpgid(child_pid) == process.pid:
								os.kill(child_pid, signal.SIGKILL)
						except ProcessLookupError:
							pass

	def run_guarded_supervisor_loss(self, approved, internal_restart=False, single_pass=False, wrapper_loss=False, unguarded_respawn=False):
		self.make_executable(
			"egl_trial_supervisor.py",
			'#!/bin/sh\nprintf "%s\\n" "$$" > "$sysconfdir/supervisor-pid"\n'
			'exec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" "$@"\n',
		)
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\n"
			"from pathlib import Path\n"
			"import os,time\n"
			"root = Path(os.environ['sysconfdir'])\n"
			"if os.environ.get('E2EGL_TRIAL_ACTIVE') == '1':\n"
			" fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
			" os.write(fd, b'\\x01')\n"
			" assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
			" (root / 'child-started').touch()\n"
			" deadline = time.monotonic() + 20\n"
			" while root.exists() and not (root / 'stop-child').exists() and time.monotonic() < deadline:\n"
			"  if (root / 'probe-child').exists(): (root / 'child-active').touch()\n"
			"  time.sleep(0.01)\n"
			" if root.exists(): (root / 'child-ended').touch()\n"
			"else:\n"
			" if os.environ.get('RESPAWN_PROBE') == '1':\n"
			"  active = root / 'child-active'\n"
			"  active.unlink()\n"
			"  deadline = time.monotonic() + 5\n"
			"  while not active.exists():\n"
			"   if time.monotonic() >= deadline: raise RuntimeError('orphan did not respond')\n"
			"   time.sleep(0.01)\n"
			" (root / 'framebuffer-started').touch()\n",
		)
		path = self.root / "guard"
		guard.provision(path)
		normal_path = self.root / "normal-guard"
		guard.provision(normal_path)
		functions = "\n".join(launcher_function(name) for name in ("prepare_egl_trial", "finish_egl_trial", "run_enigma"))
		start = functions + "\nprepare_egl_trial; (run_enigma)"
		trial = functions + "\nprepare_egl_trial; (run_enigma); RET=$?; echo supervisor_status=$RET; finish_egl_trial; echo result=$RET"
		if single_pass:
			trial = launcher_function("egl_guard_allow_iteration") + "\n" + functions + "\n" + launcher_loop_entry() + (
				'prepare_egl_trial; (run_enigma); RET=$?; echo supervisor_status=$RET; finish_egl_trial; echo result=$RET; '
				'if [ "$RET" -eq 3 ]; then : > "$sysconfdir/probe-child"; i=0; '
				'while [ ! -f "$sysconfdir/child-active" ]; do '
				'[ "$i" -lt 500 ] || exit 1; i=$((i + 1)); sleep 0.01; done; continue; fi; break; done'
			)
			if wrapper_loss:
				trial = 'trap \'printf "%s\\n" "$?" > "$sysconfdir/launcher-exit"\' EXIT\n' + trial
		elif internal_restart:
			trial += (
				'; if [ "$RET" -eq 3 ]; then '
				': > "$sysconfdir/probe-child"; i=0; '
				'while [ ! -f "$sysconfdir/child-active" ]; do '
				'[ "$i" -lt 500 ] || exit 1; i=$((i + 1)); sleep 0.01; done; '
				'unset E2EGL_GUARDED_SINGLE_PASS; prepare_egl_trial; (run_enigma); fi'
			)
		env = os.environ.copy()
		env.update({
			"bindir": str(self.bin), "sysconfdir": str(self.root),
			"EGL_TRIAL_RUNTIME": str(self.root), "EGL_TRIAL_REQUEST": str(self.request),
			"COREDUMP_ENABLED": "0", "GST_DIAGNOSTICS": "0", "FILE": "", "LIBS": "",
			"DEBUG_LVL": "3", "DEBUG_TIME": "2", "TRIAL_TEST_PYTHON": sys.executable,
			"TRIAL_TEST_SUPERVISOR": str(SUPERVISOR),
		})
		command = [sys.executable, str(GUARDED_LAUNCH), str(path), "--", "sh", "-c", start]
		normal_command = [sys.executable, str(GUARDED_LAUNCH), str(normal_path), "--", "sh", "-c", start]
		framebuffer = self.root / "framebuffer-started"
		result = subprocess.run(normal_command, env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("framebuffer refused", result.stderr)
		self.assertFalse(framebuffer.exists())
		result = subprocess.run(normal_command, env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)
		self.assertFalse(framebuffer.exists())
		self.request.touch()
		process = None
		with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			try:
				process = subprocess.Popen(
					[sys.executable, str(GUARDED_LAUNCH), str(path), "--", "sh", "-c", trial],
					env=env, stdout=log, stderr=subprocess.STDOUT, start_new_session=True,
				)
				deadline = time.monotonic() + 8
				while True:
					directories = list(self.root.glob("enigma2-egl-trial.*"))
					if len(directories) == 1 and (directories[0] / "approve").exists() and (self.root / "child-started").exists():
						break
					self.assertIsNone(process.poll(), "trial exited before approval")
					self.assertLess(time.monotonic(), deadline, "trial did not reach readiness")
					time.sleep(0.01)
				self.assertEqual((path / "state").read_bytes(), b"ARMED\n")
				with self.assertRaises(BlockingIOError):
					with guard.locked_guard(path):
						pass
				trial_dir = directories[0]
				self.assertFalse((trial_dir / "confirmed").exists())
				if approved:
					fd = os.open(trial_dir / "approve", os.O_WRONLY | os.O_NONBLOCK)
					try:
						os.write(fd, b"\x01")
					finally:
						os.close(fd)
					while not (trial_dir / "confirmed").exists():
						self.assertIsNone(process.poll(), "trial exited before confirmation")
						self.assertLess(time.monotonic(), deadline, "approval timed out")
						time.sleep(0.01)
				supervisor_pid = int((self.root / "supervisor-pid").read_text())
				if wrapper_loss:
					process.kill()
					self.assertEqual(process.wait(timeout=5), -signal.SIGKILL)
					os.kill(supervisor_pid, 0)
					with guard.locked_guard(path) as lock:
						self.assertTrue(lock.is_armed())
					result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=5)
					self.assertEqual(result.returncode, 125, result.stderr)
					self.assertIn("guard is armed", result.stderr)
					self.assertFalse(framebuffer.exists())
				os.kill(supervisor_pid, signal.SIGKILL)
				if wrapper_loss:
					launcher_exit = self.root / "launcher-exit"
					deadline = time.monotonic() + 8
					while not launcher_exit.exists() or not launcher_exit.read_text().strip():
						self.assertLess(time.monotonic(), deadline, "orphaned launcher did not exit")
						time.sleep(0.01)
					self.assertEqual(launcher_exit.read_text().strip(), "125")
				else:
					self.assertEqual(process.wait(timeout=8), 125 if single_pass else 0)
				if single_pass:
					self.assertTrue((self.root / "child-active").exists())
					self.assertFalse(framebuffer.exists(), "guarded internal restart started framebuffer")
				elif internal_restart:
					self.assertTrue((self.root / "child-active").exists())
					self.assertTrue(framebuffer.exists(), "internal simulated framebuffer did not start")
					framebuffer.unlink()
				(self.root / "probe-child").touch()
				deadline = time.monotonic() + 5
				while not (self.root / "child-active").exists():
					self.assertLess(time.monotonic(), deadline, "orphaned child did not respond")
					time.sleep(0.01)
				result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=5)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("guard is armed", result.stderr)
				self.assertFalse(framebuffer.exists())
				if unguarded_respawn:
					self.assertFalse(self.request.exists())
					(self.root / "child-active").unlink()
					deadline = time.monotonic() + 5
					while not (self.root / "child-active").exists():
						self.assertLess(time.monotonic(), deadline, "orphaned child stopped responding")
						time.sleep(0.01)
					self.make_executable("showiframe", '#!/bin/sh\n: > "$sysconfdir/backdrop-started"\n')
					data = self.root / "share" / "enigma2"
					data.mkdir(parents=True)
					(data / "backdrop.mvi").touch()
					respawn_env = env.copy()
					respawn_env.pop("E2EGL_GUARDED_SINGLE_PASS", None)
					respawn_env["datadir"] = str(data.parent)
					respawn_env["RESPAWN_PROBE"] = "1"
					respawn = (
						launcher_backdrop() + "\n" + launcher_function("egl_guard_allow_iteration") + "\n" + functions + "\n"
						+ launcher_loop_entry() + 'prepare_egl_trial; (run_enigma) || exit $?; break; done'
					)
					result = subprocess.run(["sh", "-c", respawn], env=respawn_env, capture_output=True, text=True, timeout=8)
					self.assertEqual(result.returncode, 0, result.stderr)
					self.assertTrue((self.root / "backdrop-started").exists())
					self.assertTrue(framebuffer.exists(), "unguarded simulated respawn did not start framebuffer")
					(self.root / "child-active").unlink()
					deadline = time.monotonic() + 5
					while not (self.root / "child-active").exists():
						self.assertLess(time.monotonic(), deadline, "orphaned child stopped responding after respawn")
						time.sleep(0.01)
					self.assertEqual((path / "state").read_bytes(), b"ARMED\n")
				log.seek(0)
				output = log.read()
				self.assertIn("supervisor_status=137", output)
				self.assertIn("result=3", output)
				if single_pass:
					self.assertIn("Guarded experimental session cannot restart internally", output)
				self.assertIn("Cannot remove EGL trial state", output)
				self.assertIn("EGL trial exited unexpectedly" if approved else "EGL trial not confirmed", output)
				self.assertTrue((trial_dir / "cancel").exists())
				self.assertEqual((trial_dir / "approve").exists(), not approved)
			finally:
				(self.root / "stop-child").touch()
				if process is not None and process.poll() is None:
					os.killpg(process.pid, signal.SIGKILL)
					process.wait(timeout=5)
				elif wrapper_loss and process is not None and not (self.root / "launcher-exit").exists():
					try:
						os.killpg(process.pid, signal.SIGKILL)
					except ProcessLookupError:
						pass
				if (self.root / "child-started").exists():
					deadline = time.monotonic() + 5
					while not (self.root / "child-ended").exists() and time.monotonic() < deadline:
						time.sleep(0.01)

	def test_real_supervisor_restarts_after_ready_without_approval(self):
		self.make_executable(
			"egl_trial_supervisor.py",
			'#!/bin/sh\n[ "$1" = "--manual-confirm" ] && [ "$2" = "--notify-approval" ] || exit 1\n'
			'shift 3\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" --manual-confirm --notify-approval 0.5 "$@"\n',
		)
		for revoke in (False, True):
			with self.subTest(revoke=revoke):
				self.make_executable(
					"enigma2",
					"#!/usr/bin/env python3\nimport os,time\n"
					"if os.environ.get('E2EGL_TRIAL_ACTIVE') == '1':\n"
					" fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
					" os.write(fd, b'\\x01')\n"
					" assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
					" if %r: os.write(fd, b'\\x00')\n" % revoke +
					" time.sleep(20)\n"
					"else:\n"
					" print('backend=framebuffer')\n",
				)
				self.request.touch()
				result = self.run_launcher(
					"prepare_egl_trial; (run_enigma); RET=$?; finish_egl_trial; echo result=$RET; "
					"prepare_egl_trial; (run_enigma)",
				)
				self.assertEqual(result.returncode, 0, result.stderr)
				self.assertIn("Waiting for manual confirmation", result.stderr)
				self.assertIn("Child readiness channel closed or revoked" if revoke else "Confirmation timed out", result.stderr)
				self.assertIn("result=3", result.stdout)
				self.assertIn("backend=framebuffer", result.stdout)
				self.assertFalse(self.request.exists())
				self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	@unittest.skipUnless(os.name == "posix", "requires POSIX descriptor passing")
	def test_opt_in_heartbeat_timeout_restarts_confirmed_trial(self):
		self.make_executable(
			"egl_trial_supervisor.py",
			'#!/bin/sh\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" --heartbeat-timeout 1.0 "$@"\n',
		)
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\nimport os,time\n"
			"if os.environ.get('E2EGL_TRIAL_ACTIVE') == '1':\n"
			" fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
			" os.write(fd, b'\\x01')\n"
			" assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
			" root = os.environ['sysconfdir']\n"
			" os.write(fd, b'\\x04')\n"
			" open(os.path.join(root, 'heartbeat-started'), 'w').close()\n"
			" while not os.path.exists(os.path.join(root, 'operator-done')):\n"
			"  os.write(fd, b'\\x04'); time.sleep(0.05)\n"
			" assert os.read(fd, 1) == b'\\x05'\n"
			" print('heartbeat-stopped', flush=True)\n"
			" while True: time.sleep(1)\n"
			"else:\n"
			" print('backend=framebuffer-simulated')\n",
		)
		self.request.touch()
		result = self.run_launcher(
			"prepare_egl_trial; "
			"(i=0; while [ ! -p \"$EGL_TRIAL_DIR/approve\" ] || [ ! -f \"$sysconfdir/heartbeat-started\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			"sleep 1.5; printf '\\001' > \"$EGL_TRIAL_DIR/approve\"; "
			"i=0; while [ ! -f \"$EGL_TRIAL_DIR/confirmed\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			": > \"$sysconfdir/operator-done\") & operator=$!; "
			"(run_enigma); RET=$?; echo supervisor_status=$RET; wait \"$operator\" || echo operator-failed; "
			"finish_egl_trial; echo result=$RET; prepare_egl_trial; (run_enigma)",
			timeout=10,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertNotIn("operator-failed", result.stdout)
		self.assertIn("Manual confirmation received", result.stderr)
		self.assertIn("heartbeat-stopped", result.stdout)
		self.assertIn("Child heartbeat timed out", result.stderr)
		self.assertIn("supervisor_status=124", result.stdout)
		self.assertIn("EGL trial failed after confirmation; returning to framebuffer", result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("backend=framebuffer-simulated", result.stdout)
		self.assertLess(result.stdout.index("heartbeat-stopped"), result.stdout.index("supervisor_status=124"))
		self.assertLess(result.stdout.index("result=3"), result.stdout.index("backend=framebuffer-simulated"))
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	@unittest.skipUnless(os.name == "posix", "requires POSIX descriptor passing")
	def test_real_supervisor_restarts_after_confirmed_fatal_event(self):
		self.make_executable("egl_trial_supervisor.py", '#!/bin/sh\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" "$@"\n')
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\nimport os,time\n"
			"if os.environ.get('E2EGL_TRIAL_ACTIVE') == '1':\n"
			" fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
			" os.write(fd, b'\\x01')\n"
			" assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
			" done = os.path.join(os.environ['sysconfdir'], 'operator-done')\n"
			" deadline = time.monotonic() + 4\n"
			" while not os.path.exists(done) and time.monotonic() < deadline: time.sleep(0.01)\n"
			" assert os.path.exists(done)\n"
			" assert os.read(fd, 1) == b'\\x05'\n"
			" os.write(fd, b'\\x00\\x02')\n"
			" time.sleep(20)\n"
			"else:\n"
			" print('backend=framebuffer')\n",
		)
		self.request.touch()
		result = self.run_launcher(
			"prepare_egl_trial; "
			"(i=0; while [ ! -p \"$EGL_TRIAL_DIR/approve\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			"printf '\\001' > \"$EGL_TRIAL_DIR/approve\"; "
			"i=0; while [ ! -f \"$EGL_TRIAL_DIR/confirmed\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			": > \"$sysconfdir/operator-done\") & operator=$!; "
			"(run_enigma); RET=$?; wait \"$operator\" || echo operator-failed; "
			"finish_egl_trial; echo result=$RET; prepare_egl_trial; (run_enigma)",
			timeout=8,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertNotIn("operator-failed", result.stdout)
		self.assertIn("Manual confirmation received", result.stderr)
		self.assertIn("Child reported fatal or invalid trial event", result.stderr)
		self.assertIn("EGL trial failed after confirmation; returning to framebuffer", result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("backend=framebuffer", result.stdout)
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_real_supervisor_restarts_after_manual_cancellation(self):
		self.make_executable("egl_trial_supervisor.py", '#!/bin/sh\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" "$@"\n')
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\nimport os,time\n"
			"if os.environ.get('E2EGL_TRIAL_ACTIVE') == '1':\n"
			" fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
			" os.write(fd, b'\\x01')\n"
			" assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
			" time.sleep(20)\n"
			"else:\n"
			" print('backend=framebuffer')\n",
		)
		self.request.touch()
		result = self.run_launcher(
			"prepare_egl_trial; "
			"(i=0; while [ ! -p \"$EGL_TRIAL_DIR/approve\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			"printf '\\001' > \"$EGL_TRIAL_DIR/approve\"; "
			"i=0; while [ ! -f \"$EGL_TRIAL_DIR/confirmed\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			"printf '\\001' > \"$EGL_TRIAL_DIR/cancel\") & operator=$!; "
			"(run_enigma); RET=$?; wait \"$operator\" || echo operator-failed; "
			"finish_egl_trial; echo result=$RET; prepare_egl_trial; (run_enigma)",
			timeout=8,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertNotIn("operator-failed", result.stdout)
		self.assertIn("Manual cancellation requested", result.stderr)
		self.assertIn("EGL trial failed after confirmation; returning to framebuffer", result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("backend=framebuffer", result.stdout)
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))

	def test_real_supervisor_restarts_after_unconfirmed_manual_cancellation(self):
		self.make_executable("egl_trial_supervisor.py", '#!/bin/sh\nexec "$TRIAL_TEST_PYTHON" "$TRIAL_TEST_SUPERVISOR" "$@"\n')
		self.make_executable(
			"enigma2",
			"#!/usr/bin/env python3\nimport os,time\n"
			"if os.environ.get('E2EGL_TRIAL_ACTIVE') == '1':\n"
			" fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
			" os.write(fd, b'\\x01')\n"
			" assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
			" time.sleep(20)\n"
			"else:\n"
			" print('backend=framebuffer')\n",
		)
		self.request.touch()
		result = self.run_launcher(
			"prepare_egl_trial; "
			"(i=0; while [ ! -p \"$EGL_TRIAL_DIR/approve\" ]; do "
			"[ \"$i\" -lt 300 ] || exit 1; i=$((i + 1)); sleep 0.01; done; "
			"[ ! -e \"$EGL_TRIAL_DIR/confirmed\" ] || exit 1; "
			"printf '\\001' > \"$EGL_TRIAL_DIR/cancel\") & operator=$!; "
			"(run_enigma); RET=$?; wait \"$operator\" || echo operator-failed; "
			"finish_egl_trial; echo result=$RET; prepare_egl_trial; (run_enigma)",
			timeout=8,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertNotIn("operator-failed", result.stdout)
		self.assertIn("Manual cancellation requested", result.stderr)
		self.assertIn("EGL trial not confirmed; returning to framebuffer", result.stderr)
		self.assertIn("result=3", result.stdout)
		self.assertIn("backend=framebuffer", result.stdout)
		self.assertFalse(self.request.exists())
		self.assertFalse(list(self.root.glob("enigma2-egl-trial.*")))


if __name__ == "__main__":
	unittest.main()
