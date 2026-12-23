import errno
import os
from pathlib import Path
import select
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock


TOOLS = Path(__file__).resolve().parents[1] / "tools"
WRAPPER = TOOLS / "egl_trial_guarded_launch.py"
BOOT_POLICY = TOOLS / "egl_trial_boot_policy.py"
EXPERIMENTAL_START = TOOLS / "egl_trial_experimental_start.py"
SUPERVISOR = TOOLS / "egl_trial_supervisor.py"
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

	def test_boot_transition_requires_success_before_ready(self):
		with guard.locked_guard(self.path) as lock:
			lock.begin_boot()
			self.assertEqual((self.path / "state").read_bytes(), b"BOOT1\n")
			with self.assertRaisesRegex(ValueError, "boot logo transition was interrupted"):
				lock.require_ready()
			lock.finish_boot()
			self.assertEqual((self.path / "state").read_bytes(), b"READY\n")
			with self.assertRaises(RuntimeError):
				lock.finish_boot()
			lock.arm()
		with guard.locked_guard(self.path) as lock:
			with self.assertRaises(RuntimeError):
				lock.begin_boot()

	def test_interrupted_boot_transition_blocks_later_graphics(self):
		with guard.locked_guard(self.path) as lock:
			lock.begin_boot()
		with guard.locked_guard(self.path) as lock:
			with self.assertRaisesRegex(ValueError, "boot logo transition was interrupted"):
				lock.require_ready()
			with self.assertRaises(RuntimeError):
				lock.finish_boot()

	def test_killed_boot_owner_leaves_graphics_blocked(self):
		code = (
			"import sys,time; sys.path.insert(0,sys.argv[1]); "
			"import egl_trial_guard as g; "
			"exec(\"with g.locked_guard(sys.argv[2]) as lock:\\n"
			" lock.begin_boot()\\n print('booting',flush=True)\\n time.sleep(20)\")"
		)
		process = subprocess.Popen(
			[sys.executable, "-c", code, str(TOOLS), str(self.path)],
			stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
		)
		try:
			readable, _, _ = select.select([process.stdout], [], [], 5)
			self.assertTrue(readable, "owner did not begin boot")
			self.assertEqual(process.stdout.readline().strip(), "booting")
			process.kill()
			process.communicate(timeout=5)
			with guard.locked_guard(self.path) as lock:
				with self.assertRaisesRegex(ValueError, "boot logo transition was interrupted"):
					lock.require_ready()
		finally:
			if process.poll() is None:
				process.kill()
				process.wait()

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

	def test_interrupted_arm_blocks_simulated_restart(self):
		owner_code = (
			"import sys,time\n"
			"sys.path.insert(0, sys.argv[1])\n"
			"import egl_trial_guard as g\n"
			"if sys.argv[3] == 'partial':\n"
			" write = g.os.write\n"
			" def interrupted_write(fd, data):\n"
			"  written = write(fd, data[:1])\n"
			"  print('partial', flush=True)\n"
			"  time.sleep(20)\n"
			"  return written\n"
			" g.os.write = interrupted_write\n"
			"with g.locked_guard(sys.argv[2]) as lock:\n"
			" lock.arm()\n"
			" print('armed', flush=True)\n"
			" time.sleep(20)\n"
		)
		restart_code = (
			"from pathlib import Path\n"
			"import sys\n"
			"sys.path.insert(0, sys.argv[1])\n"
			"import egl_trial_guard as g\n"
			"with g.locked_guard(sys.argv[2]) as lock:\n"
			" lock.require_ready()\n"
			" lock.arm()\n"
			" Path(sys.argv[3]).touch()\n"
		)
		ready_started = Path(self.temp.name) / "graphics-ready"
		result = subprocess.run(
			[sys.executable, "-c", restart_code, str(TOOLS), str(self.path), str(ready_started)],
			capture_output=True, text=True, timeout=5,
		)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertTrue(ready_started.exists())
		for stage, error in (("partial", "guard state is invalid"), ("armed", "guard is armed")):
			with self.subTest(stage=stage):
				path = Path(self.temp.name) / ("guard-" + stage)
				started = Path(self.temp.name) / ("graphics-" + stage)
				guard.provision(path)
				process = subprocess.Popen(
					[sys.executable, "-c", owner_code, str(TOOLS), str(path), stage],
					stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
				)
				try:
					readable, _, _ = select.select([process.stdout], [], [], 5)
					self.assertTrue(readable, "owner did not reach " + stage)
					self.assertEqual(process.stdout.readline().strip(), stage)
					process.kill()
					_, stderr = process.communicate(timeout=5)
					self.assertNotEqual(process.returncode, 0, stderr)
					result = subprocess.run(
						[sys.executable, "-c", restart_code, str(TOOLS), str(path), str(started)],
						capture_output=True, text=True, timeout=5,
					)
					self.assertNotEqual(result.returncode, 0)
					self.assertIn(error, result.stderr)
					self.assertFalse(started.exists())
				finally:
					if process.poll() is None:
						process.kill()
						process.wait()

	def test_simulated_boot_check_blocks_before_display_actions(self):
		root = Path(self.temp.name)
		gate_code = (
			"import subprocess,sys\n"
			"sys.path.insert(0, sys.argv[1])\n"
			"import egl_trial_guard as g\n"
			"try:\n"
			" with g.locked_guard(sys.argv[2]) as lock:\n"
			"  lock.require_ready()\n"
			"  subprocess.run([sys.executable, '-c', sys.argv[3], sys.argv[4]], check=True)\n"
			"except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:\n"
			" print('[test boot gate] %s' % error, file=sys.stderr)\n"
			" sys.exit(125)\n"
		)
		boot_code = "from pathlib import Path; import sys; Path(sys.argv[1]).write_text('console\\nvideo\\nbootlogo\\n')"

		def start(path, events):
			return subprocess.run(
				[sys.executable, "-c", gate_code, str(TOOLS), str(path), boot_code, str(events)],
				capture_output=True, text=True, timeout=5,
			)

		events = root / "boot-ready"
		result = start(self.path, events)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["console", "video", "bootlogo"])
		with guard.locked_guard(self.path) as lock:
			self.assertFalse(lock.is_armed())

		for state in ("armed", "invalid", "missing", "busy"):
			with self.subTest(state=state):
				path = root / ("boot-guard-" + state)
				events = root / ("boot-events-" + state)
				if state != "missing":
					guard.provision(path)
				if state == "armed":
					with guard.locked_guard(path) as lock:
						lock.arm()
				elif state == "invalid":
					(path / "state").write_text("invalid\n", encoding="ascii")
				if state == "busy":
					with guard.locked_guard(path):
						result = start(path, events)
				else:
					result = start(path, events)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("[test boot gate]", result.stderr)
				self.assertFalse(events.exists())

	def test_simulated_runlevel_continues_after_s70_refusal(self):
		init_code = (
			"from pathlib import Path\n"
			"import subprocess,sys\n"
			"policy, startup, guard, events = sys.argv[1:]\n"
			"events = Path(events)\n"
			"def record(event):\n"
			" with events.open('a') as f: f.write(event + '\\n')\n"
			"decision = subprocess.run([sys.executable, policy, guard], capture_output=True, text=True, timeout=5)\n"
			"print('s70=%d' % decision.returncode)\n"
			"if decision.returncode == 0 and decision.stdout == 'OMIT_BOOTLOGO\\n':\n"
			" record('s70-omitted')\n"
			"else:\n"
			" record('s70-refused')\n"
			" sys.stderr.write(decision.stderr)\n"
			" print('[simulated S70] policy failed; display actions omitted', file=sys.stderr)\n"
			"record('s95-local')\n"
			"record('networking')\n"
			"record('dropbear')\n"
			"record('inetd')\n"
			"gui = \"from pathlib import Path; import sys; f=Path(sys.argv[1]).open('a'); f.write('gui\\\\n'); f.close()\"\n"
			"for attempt in range(3):\n"
			" result = subprocess.run([sys.executable, startup, guard, '--', sys.executable, '-c', gui, str(events)], "
			"capture_output=True, text=True, timeout=5)\n"
			" print('gui=%d' % result.returncode)\n"
			" if result.stderr: sys.stderr.write(result.stderr)\n"
		)
		root = Path(self.temp.name)
		for state in ("ready", "armed", "invalid", "missing", "busy", "s70-helper-missing"):
			with self.subTest(state=state):
				path = root / ("runlevel-" + state)
				events = root / ("runlevel-events-" + state)
				if state != "missing":
					guard.provision(path)
				if state == "armed":
					with guard.locked_guard(path) as lock:
						lock.arm()
				elif state == "invalid":
					(path / "state").write_text("invalid\n", encoding="ascii")
				policy = root / "missing-s70-helper.py" if state == "s70-helper-missing" else BOOT_POLICY
				command = [sys.executable, "-c", init_code, str(policy), str(EXPERIMENTAL_START), str(path), str(events)]
				if state == "busy":
					with guard.locked_guard(path):
						result = subprocess.run(command, capture_output=True, text=True, timeout=20)
				else:
					result = subprocess.run(command, capture_output=True, text=True, timeout=20)
				self.assertEqual(result.returncode, 0, result.stderr)
				output = result.stdout.splitlines()
				expected_s70 = "s70=0" if state in ("ready", "armed") else None
				if expected_s70 is not None:
					self.assertEqual(output[0], expected_s70)
				else:
					self.assertNotEqual(output[0], "s70=0")
					self.assertIn("[simulated S70] policy failed", result.stderr)
				can_start = state in ("ready", "s70-helper-missing")
				self.assertEqual(output[1:], ["gui=0", "gui=125", "gui=125"] if can_start else ["gui=125"] * 3)
				expected_events = [
					"s70-omitted" if expected_s70 is not None else "s70-refused",
					"s95-local", "networking", "dropbear", "inetd",
				]
				if can_start:
					expected_events.append("gui")
				self.assertEqual(events.read_text().splitlines(), expected_events)
				if can_start:
					with guard.locked_guard(path) as lock:
						self.assertTrue(lock.is_armed())

	@unittest.skipUnless(sys.platform.startswith("linux"), "requires Linux boot ID")
	def test_simulated_boot_confirmation_interruption_and_repeated_s70(self):
		s70_code = (
			"from pathlib import Path\n"
			"import os,signal,subprocess,sys\n"
			"state, policy, guard, mode = sys.argv[1:]\n"
			"boot = Path('/proc/sys/kernel/random/boot_id').read_text().strip()\n"
			"if mode == 'die-before': os.kill(os.getpid(), signal.SIGKILL)\n"
			"Path(state).write_text(boot + '\\nPENDING\\n')\n"
			"if mode == 'die-after': os.kill(os.getpid(), signal.SIGKILL)\n"
			"result = subprocess.run([sys.executable, policy, guard], capture_output=True, text=True, timeout=5)\n"
			"if result.returncode != 0 or result.stdout != 'OMIT_BOOTLOGO\\n':\n"
			" sys.stderr.write(result.stderr)\n"
			" print('[test S70] policy failed', file=sys.stderr)\n"
			" sys.exit(125)\n"
			"Path(state).write_text(boot + '\\nOMIT_BOOTLOGO\\n')\n"
		)
		gui_code = (
			"from pathlib import Path\n"
			"import subprocess,sys\n"
			"state, startup, guard, events = sys.argv[1:]\n"
			"try:\n"
			" boot = Path('/proc/sys/kernel/random/boot_id').read_text().strip()\n"
			" confirmation = Path(state).read_text()\n"
			"except OSError as error:\n"
			" print('[test GUI] cannot read boot confirmation: %s' % error, file=sys.stderr)\n"
			" sys.exit(125)\n"
			"if confirmation != boot + '\\nOMIT_BOOTLOGO\\n':\n"
			" print('[test GUI] no confirmation for this boot', file=sys.stderr)\n"
			" sys.exit(125)\n"
			"gui = \"from pathlib import Path; import sys; f=Path(sys.argv[1]).open('a'); f.write('gui\\\\n'); f.close()\"\n"
			"sys.exit(subprocess.run([sys.executable, startup, guard, '--', sys.executable, '-c', gui, events], timeout=5).returncode)\n"
		)
		boot = Path("/proc/sys/kernel/random/boot_id").read_text().strip()
		self.assertRegex(boot, r"^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$")
		previous = "00000000-0000-4000-8000-000000000000"
		if previous == boot:
			previous = "11111111-1111-4111-8111-111111111111"
		cases = (
			("missing", None, None, None, False),
			("stale", previous, "die-before", -signal.SIGKILL, False),
			("interrupted", None, "die-after", -signal.SIGKILL, False),
			("policy-failed", None, "policy-failed", 125, False),
			("success", None, "success", 0, True),
			("repeated-interrupted", boot, "die-before", -signal.SIGKILL, True),
		)
		for name, initial_boot, mode, expected_s70, starts_gui in cases:
			with self.subTest(case=name):
				root = Path(self.temp.name) / ("boot-confirmation-" + name)
				root.mkdir()
				path = root / "guard"
				guard.provision(path)
				confirmation = root / "confirmation"
				events = root / "events"
				if initial_boot is not None:
					confirmation.write_text(initial_boot + "\nOMIT_BOOTLOGO\n")
				if mode is not None:
					policy = root / "missing-policy.py" if mode == "policy-failed" else BOOT_POLICY
					s70 = subprocess.run(
						[sys.executable, "-c", s70_code, str(confirmation), str(policy), str(path), mode],
						capture_output=True, text=True, timeout=8,
					)
					self.assertEqual(s70.returncode, expected_s70, s70.stderr)
				if mode in ("die-after", "policy-failed"):
					self.assertEqual(confirmation.read_text(), boot + "\nPENDING\n")
				events.write_text("networking\ndropbear\ninetd\n")
				statuses = []
				errors = []
				for _ in range(2):
					result = subprocess.run(
						[sys.executable, "-c", gui_code, str(confirmation), str(EXPERIMENTAL_START),
							str(path), str(events)],
						capture_output=True, text=True, timeout=8,
					)
					statuses.append(result.returncode)
					errors.append(result.stderr)
				self.assertEqual(statuses, [0, 125] if starts_gui else [125, 125], "\n".join(errors))
				self.assertEqual(events.read_text().splitlines(),
					["networking", "dropbear", "inetd"] + (["gui"] if starts_gui else []))
				with guard.locked_guard(path) as lock:
					self.assertEqual(lock.is_armed(), starts_gui)

	def test_simulated_trial_boot_omits_bootlogo_and_fails_closed(self):
		root = Path(self.temp.name)
		init_code = (
			"from pathlib import Path\n"
			"import subprocess,sys\n"
			"mode, wrapper, policy, guard, events = sys.argv[1:]\n"
			"if mode not in ('normal', 'trial'):\n"
			" print('unknown simulated boot policy', file=sys.stderr)\n"
			" sys.exit(64)\n"
			"s65 = \"from pathlib import Path; import sys; f=Path(sys.argv[1]).open('a'); f.write('s65\\\\n'); f.close()\"\n"
			"boot = \"from pathlib import Path; import sys; f=Path(sys.argv[1]).open('a'); f.write('console\\\\nvideo\\\\nbootlogo\\\\n'); f.close()\"\n"
			"gui = \"from pathlib import Path; import sys; f=Path(sys.argv[-1]).open('a'); f.write('gui\\\\n'); f.close()\"\n"
			"trial_gui = \"from pathlib import Path; import sys; assert Path(sys.argv[1]).read_bytes() == b'ARMED\\\\n'; \" + gui\n"
			"subprocess.run([sys.executable, '-c', s65, events], check=True)\n"
			"if mode == 'normal':\n"
			" subprocess.run([sys.executable, '-c', boot, events], check=True)\n"
			" subprocess.run([sys.executable, '-c', gui, events], check=True)\n"
			"else:\n"
			" decision = subprocess.run([sys.executable, policy, guard], capture_output=True, text=True)\n"
			" if decision.returncode != 0 or decision.stdout != 'OMIT_BOOTLOGO\\n':\n"
			"  print('[test boot] invalid or unavailable policy', file=sys.stderr)\n"
			"  sys.stderr.write(decision.stderr)\n"
			"  sys.exit(125)\n"
			" sys.exit(subprocess.run([sys.executable, wrapper, guard, '--', sys.executable, '-c', trial_gui, "
			"str(Path(guard) / 'state'), events]).returncode)\n"
		)

		def start(mode, path, events, policy=BOOT_POLICY):
			return subprocess.run(
				[sys.executable, "-c", init_code, mode, str(WRAPPER), str(policy), str(path), str(events)],
				capture_output=True, text=True, timeout=8,
			)

		events = root / "normal-events"
		result = start("normal", root / "unused-guard", events)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["s65", "console", "video", "bootlogo", "gui"])

		events = root / "trial-events"
		result = start("trial", self.path, events)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["s65", "gui"])
		with guard.locked_guard(self.path) as lock:
			self.assertTrue(lock.is_armed())
		result = start("trial", self.path, events)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["s65", "gui", "s65"])

		for state in ("invalid", "missing", "busy"):
			with self.subTest(state=state):
				path = root / ("trial-guard-" + state)
				events = root / ("trial-events-" + state)
				if state != "missing":
					guard.provision(path)
				if state == "invalid":
					(path / "state").write_text("invalid\n", encoding="ascii")
				if state == "busy":
					with guard.locked_guard(path):
						result = start("trial", path, events)
				else:
					result = start("trial", path, events)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("[EGL boot policy]", result.stderr)
				self.assertEqual(events.read_text().splitlines(), ["s65"])

		events = root / "missing-policy-events"
		result = start("trial", self.path, events, root / "missing-policy.py")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("[test boot] invalid or unavailable policy", result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["s65"])

		bad_policy = root / "bad-policy.py"
		bad_policy.write_text("print('ALLOW_BOOTLOGO')\n", encoding="utf-8")
		events = root / "bad-policy-events"
		result = start("trial", self.path, events, bad_policy)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("[test boot] invalid or unavailable policy", result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["s65"])

		events = root / "unknown-events"
		result = start("unknown", self.path, events)
		self.assertEqual(result.returncode, 64, result.stderr)
		self.assertIn("unknown simulated boot policy", result.stderr)
		self.assertFalse(events.exists())

	def test_simulated_gui_requires_current_boot_confirmation(self):
		root = Path(self.temp.name)
		confirmation = root / "boot-confirmation"
		events = root / "confirmed-boot-events"
		s70_code = (
			"from pathlib import Path\n"
			"import subprocess,sys\n"
			"boot, confirmation, policy, guard = sys.argv[1:]\n"
			"state = Path(confirmation)\n"
			"if state.exists() and state.read_text().splitlines()[:1] == [boot]:\n"
			" state.write_text(boot + '\\nPENDING\\n')\n"
			" print('[test S70] Already attempted in this boot', file=sys.stderr)\n"
			" sys.exit(125)\n"
			"state.write_text(boot + '\\nPENDING\\n')\n"
			"result = subprocess.run([sys.executable, policy, guard], capture_output=True, text=True)\n"
			"if result.returncode != 0 or result.stdout != 'OMIT_BOOTLOGO\\n':\n"
			" sys.stderr.write(result.stderr)\n"
			" sys.exit(125)\n"
			"Path(confirmation).write_text(boot + '\\nOMIT_BOOTLOGO\\n')\n"
		)
		gui_entry_code = (
			"from pathlib import Path\n"
			"import subprocess,sys\n"
			"boot, confirmation, startup, guard, events = sys.argv[1:]\n"
			"try:\n"
			" result = Path(confirmation).read_text()\n"
			"except OSError as error:\n"
			" print('[test GUI entry] Cannot read confirmation: %s' % error, file=sys.stderr)\n"
			" sys.exit(125)\n"
			"if result != boot + '\\nOMIT_BOOTLOGO\\n':\n"
			" print('[test GUI entry] No confirmation for this boot', file=sys.stderr)\n"
			" sys.exit(125)\n"
			"gui = \"from pathlib import Path; import sys; Path(sys.argv[1]).write_text('gui\\\\n')\"\n"
			"sys.exit(subprocess.run([sys.executable, startup, guard, '--', sys.executable, "
			"'-c', gui, events]).returncode)\n"
		)

		def s70(boot, policy=BOOT_POLICY):
			return subprocess.run(
				[sys.executable, "-c", s70_code, boot, str(confirmation), str(policy), str(self.path)],
				capture_output=True, text=True, timeout=8,
			)

		def gui_entry(boot):
			return subprocess.run(
				[sys.executable, "-c", gui_entry_code, boot, str(confirmation),
					str(EXPERIMENTAL_START), str(self.path), str(events)],
				capture_output=True, text=True, timeout=8,
			)

		result = gui_entry("boot-a")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Cannot read confirmation", result.stderr)
		self.assertFalse(events.exists())

		result = s70("boot-a")
		self.assertEqual(result.returncode, 0, result.stderr)
		result = gui_entry("boot-b")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("No confirmation for this boot", result.stderr)
		self.assertFalse(events.exists())
		result = s70("boot-a")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Already attempted", result.stderr)
		result = gui_entry("boot-a")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("No confirmation for this boot", result.stderr)
		self.assertFalse(events.exists())

		result = s70("boot-b", root / "missing-policy.py")
		self.assertEqual(result.returncode, 125, result.stderr)
		result = gui_entry("boot-b")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("No confirmation for this boot", result.stderr)
		self.assertFalse(events.exists())
		result = s70("boot-b")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Already attempted", result.stderr)
		self.assertEqual(gui_entry("boot-b").returncode, 125)
		self.assertFalse(events.exists())

		with guard.locked_guard(self.path):
			result = s70("boot-c")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Guard is busy", result.stderr)
		result = subprocess.run(
			[sys.executable, str(BOOT_POLICY), str(self.path)], capture_output=True, text=True, timeout=5,
		)
		self.assertEqual(result.stdout, "OMIT_BOOTLOGO\n")
		self.assertEqual(result.returncode, 0, result.stderr)
		result = gui_entry("boot-c")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("No confirmation for this boot", result.stderr)
		self.assertFalse(events.exists())
		self.assertEqual((self.path / "state").read_bytes(), b"READY\n")

		result = s70("boot-d")
		self.assertEqual(result.returncode, 0, result.stderr)
		result = gui_entry("boot-d")
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text(), "gui\n")
		self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")
		result = gui_entry("boot-d")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)
		self.assertEqual(events.read_text(), "gui\n")

	def test_simulated_confirmation_can_change_after_gui_check(self):
		root = Path(self.temp.name)
		confirmation = root / "race-confirmation"
		checked = root / "race-checked"
		resume = root / "race-resume"
		events = root / "race-gui-events"
		confirmation.write_text("boot-a\nOMIT_BOOTLOGO\n")
		gui_entry_code = (
			"from pathlib import Path\n"
			"import subprocess,sys,time\n"
			"confirmation, checked, resume, startup, guard, events = sys.argv[1:]\n"
			"if Path(confirmation).read_text() != 'boot-a\\nOMIT_BOOTLOGO\\n':\n"
			" print('[test GUI entry] No confirmation for this boot', file=sys.stderr)\n"
			" sys.exit(125)\n"
			"Path(checked).touch()\n"
			"deadline = time.monotonic() + 10\n"
			"while not Path(resume).exists():\n"
			" if time.monotonic() >= deadline: sys.exit(124)\n"
			" time.sleep(0.01)\n"
			"gui = \"from pathlib import Path; import sys; Path(sys.argv[1]).write_text('gui\\\\n')\"\n"
			"sys.exit(subprocess.run([sys.executable, startup, guard, '--', sys.executable, "
			"'-c', gui, events]).returncode)\n"
		)
		s70_retry_code = (
			"from pathlib import Path\n"
			"import sys\n"
			"state = Path(sys.argv[1])\n"
			"assert state.read_text() == 'boot-a\\nOMIT_BOOTLOGO\\n'\n"
			"state.write_text('boot-a\\nPENDING\\n')\n"
			"print('[test S70] Already attempted in this boot', file=sys.stderr)\n"
			"sys.exit(125)\n"
		)
		command = [
			sys.executable, "-c", gui_entry_code, str(confirmation), str(checked), str(resume),
			str(EXPERIMENTAL_START), str(self.path), str(events),
		]
		with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
			try:
				deadline = time.monotonic() + 5
				while not checked.exists():
					self.assertIsNone(process.poll(), "GUI entry exited before checking confirmation")
					self.assertLess(time.monotonic(), deadline, "GUI entry did not check confirmation")
					time.sleep(0.01)
				self.assertEqual((self.path / "state").read_bytes(), b"READY\n")

				result = subprocess.run(
					[sys.executable, "-c", s70_retry_code, str(confirmation)],
					capture_output=True, text=True, timeout=5,
				)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("Already attempted", result.stderr)
				self.assertEqual(confirmation.read_text(), "boot-a\nPENDING\n")

				result = subprocess.run(command, capture_output=True, text=True, timeout=5)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("No confirmation for this boot", result.stderr)
				self.assertFalse(events.exists())

				resume.touch()
				exit_status = process.wait(timeout=10)
				log.seek(0)
				self.assertEqual(exit_status, 0, log.read())
				self.assertEqual(events.read_text(), "gui\n")
				self.assertEqual(confirmation.read_text(), "boot-a\nPENDING\n")
				self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")
			finally:
				if process.poll() is None:
					process.kill()
					process.wait(timeout=5)

	def test_simulated_guard_serializes_confirmation_and_arming(self):
		root = Path(self.temp.name)
		gui_code = (
			"from pathlib import Path\n"
			"import subprocess,sys,time\n"
			"tools, guard, confirmation, checked, resume, events = sys.argv[1:]\n"
			"sys.path.insert(0, tools)\n"
			"import egl_trial_guard as g\n"
			"try:\n"
			" with g.locked_guard(guard) as lock:\n"
			"  if Path(confirmation).read_text() != 'boot-a\\nOMIT_BOOTLOGO\\n':\n"
			"   print('[test GUI] No confirmation for this boot', file=sys.stderr)\n"
			"   sys.exit(125)\n"
			"  Path(checked).touch()\n"
			"  deadline = time.monotonic() + 10\n"
			"  while not Path(resume).exists():\n"
			"   if time.monotonic() >= deadline: sys.exit(124)\n"
			"   time.sleep(0.01)\n"
			"  lock.arm()\n"
			"  child = \"from pathlib import Path; import sys; \""
			" + \"assert Path(sys.argv[1]).read_bytes() == b'ARMED\\\\n'; Path(sys.argv[2]).write_text('gui\\\\n')\"\n"
			"  subprocess.run([sys.executable, '-c', child, str(Path(guard) / 'state'), events], check=True)\n"
			"except (OSError, ValueError, RuntimeError) as error:\n"
			" print('[test GUI] %s' % error, file=sys.stderr)\n"
			" sys.exit(125)\n"
		)
		s70_code = (
			"from pathlib import Path\n"
			"import sys\n"
			"tools, guard, confirmation = sys.argv[1:]\n"
			"sys.path.insert(0, tools)\n"
			"import egl_trial_guard as g\n"
			"try:\n"
			" with g.locked_guard(guard) as lock:\n"
			"  lock.is_armed()\n"
			"  Path(confirmation).write_text('boot-a\\nPENDING\\n')\n"
			"  print('[test S70] Already attempted in this boot', file=sys.stderr)\n"
			"except BlockingIOError:\n"
			" print('[test S70] Guard is busy', file=sys.stderr)\n"
			"sys.exit(125)\n"
		)

		def command(path, confirmation, checked, resume, events):
			return [
				sys.executable, "-c", gui_code, str(TOOLS), str(path), str(confirmation),
				str(checked), str(resume), str(events),
			]

		def s70(path, confirmation):
			return subprocess.run(
				[sys.executable, "-c", s70_code, str(TOOLS), str(path), str(confirmation)],
				capture_output=True, text=True, timeout=5,
			)

		confirmation = root / "before-confirmation"
		checked = root / "before-checked"
		resume = root / "before-resume"
		events = root / "before-events"
		confirmation.write_text("boot-a\nOMIT_BOOTLOGO\n")
		result = s70(self.path, confirmation)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Already attempted", result.stderr)
		result = subprocess.run(
			command(self.path, confirmation, checked, resume, events), capture_output=True, text=True, timeout=5,
		)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("No confirmation", result.stderr)
		self.assertFalse(checked.exists())
		self.assertFalse(events.exists())
		self.assertEqual((self.path / "state").read_bytes(), b"READY\n")

		path = root / "held-guard"
		guard.provision(path)
		confirmation = root / "held-confirmation"
		checked = root / "held-checked"
		resume = root / "held-resume"
		events = root / "held-events"
		confirmation.write_text("boot-a\nOMIT_BOOTLOGO\n")
		with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			process = subprocess.Popen(command(path, confirmation, checked, resume, events), stdout=log, stderr=log)
			try:
				deadline = time.monotonic() + 5
				while not checked.exists():
					self.assertIsNone(process.poll(), "GUI exited before checking confirmation")
					self.assertLess(time.monotonic(), deadline, "GUI did not check confirmation")
					time.sleep(0.01)
				result = s70(path, confirmation)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("Guard is busy", result.stderr)
				self.assertEqual(confirmation.read_text(), "boot-a\nOMIT_BOOTLOGO\n")
				self.assertEqual((path / "state").read_bytes(), b"READY\n")
				self.assertFalse(events.exists())

				resume.touch()
				exit_status = process.wait(timeout=10)
				log.seek(0)
				self.assertEqual(exit_status, 0, log.read())
				self.assertEqual(events.read_text(), "gui\n")
				self.assertEqual((path / "state").read_bytes(), b"ARMED\n")

				result = s70(path, confirmation)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("Already attempted", result.stderr)
				self.assertEqual(confirmation.read_text(), "boot-a\nPENDING\n")
				result = subprocess.run(
					command(path, confirmation, checked, resume, events), capture_output=True, text=True, timeout=5,
				)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("No confirmation", result.stderr)
				self.assertEqual(events.read_text(), "gui\n")
			finally:
				if process.poll() is None:
					process.kill()
					process.wait(timeout=5)

	def test_simulated_coordinator_orders_failures_and_channel_loss(self):
		root = Path(self.temp.name)
		gui_code = (
			"from pathlib import Path\n"
			"import os,sys,time\n"
			"root = Path(sys.argv[1])\n"
			"(root / 'gui-pid').write_text(str(os.getpid()))\n"
			"with (root / 'events').open('a') as events: events.write('gui\\n')\n"
			"(root / 'gui-started').touch()\n"
			"deadline = time.monotonic() + 30\n"
			"while root.exists() and not (root / 'stop-gui').exists() and time.monotonic() < deadline:\n"
			" if (root / 'probe').exists(): (root / 'active').write_text((root / 'probe').read_text())\n"
			" time.sleep(0.01)\n"
			"if root.exists(): (root / 'gui-ended').touch()\n"
		)
		coordinator_code = (
			"from contextlib import ExitStack\n"
			"from pathlib import Path\n"
			"import socket,subprocess,sys\n"
			"fd, tools, guard, root, gui = sys.argv[1:]\n"
			"sys.path.insert(0, tools)\n"
			"import egl_trial_guard as g\n"
			"state = 'PENDING'\n"
			"try:\n"
			" with socket.socket(fileno=int(fd)) as channel, ExitStack() as stack:\n"
			"  while True:\n"
			"   request = channel.recv(1)\n"
			"   if not request: break\n"
			"   if request == b'S' and state == 'PENDING':\n"
			"    state, reply = 'READY', b'R'\n"
			"   elif request == b'F':\n"
			"    state, reply = 'FAILED', b'F'\n"
			"   elif request == b'A' and state == 'READY':\n"
			"    try:\n"
			"     lock = stack.enter_context(g.locked_guard(guard))\n"
			"     lock.arm()\n"
			"     subprocess.Popen([sys.executable, '-c', gui, root], stdin=subprocess.DEVNULL, "
			"stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
			"     state, reply = 'STARTED', b'G'\n"
			"    except (OSError, ValueError, RuntimeError) as error:\n"
			"     print('[test coordinator] %s' % error, file=sys.stderr)\n"
			"     state, reply = 'FAILED', b'X'\n"
			"   else:\n"
			"    reply = b'X'\n"
			"   channel.sendall(reply)\n"
			"except (BrokenPipeError, ConnectionResetError) as error:\n"
			" print('[test coordinator] Channel lost: %s' % error, file=sys.stderr)\n"
			" sys.exit(125)\n"
		)
		sessions = []
		gui_roots = []

		def start(name, path=None):
			directory = root / name
			directory.mkdir()
			if path is None:
				path = directory / "guard"
				guard.provision(path)
			client, server = socket.socketpair()
			client.settimeout(5)
			log = tempfile.TemporaryFile(mode="w+t", encoding="utf-8")
			try:
				process = subprocess.Popen(
					[sys.executable, "-c", coordinator_code, str(server.fileno()), str(TOOLS),
						str(path), str(directory), gui_code],
					pass_fds=(server.fileno(),), start_new_session=True, stdout=log, stderr=log,
				)
			except OSError:
				client.close()
				log.close()
				raise
			finally:
				server.close()
			sessions.append((process, client, log))
			gui_roots.append((directory, process))
			return process, client, path, directory

		def request(client, message):
			client.sendall(message)
			reply = client.recv(1)
			self.assertTrue(reply, "coordinator closed before acknowledging the request")
			return reply

		def wait_for(path):
			deadline = time.monotonic() + 5
			while not path.exists():
				self.assertLess(time.monotonic(), deadline, "timed out waiting for " + path.name)
				time.sleep(0.01)

		def probe(directory, token):
			(directory / "probe").write_text(token)
			deadline = time.monotonic() + 5
			while not (directory / "active").exists() or (directory / "active").read_text() != token:
				self.assertLess(time.monotonic(), deadline, "simulated GUI did not respond")
				time.sleep(0.01)

		try:
			process, client, path, directory = start("failure-before")
			self.assertEqual(request(client, b'A'), b'X')
			self.assertEqual(request(client, b'S'), b'R')
			self.assertEqual(request(client, b'F'), b'F')
			self.assertEqual(request(client, b'S'), b'X')
			self.assertEqual(request(client, b'A'), b'X')
			self.assertFalse((directory / "events").exists())
			self.assertEqual((path / "state").read_bytes(), b"READY\n")

			process, client, path, directory = start("failure-after")
			self.assertEqual(request(client, b'S'), b'R')
			self.assertEqual(request(client, b'A'), b'G')
			wait_for(directory / "gui-started")
			gui_pid = int((directory / "gui-pid").read_text())
			self.assertEqual(os.getpgid(gui_pid), process.pid)
			self.assertEqual(request(client, b'F'), b'F')
			self.assertEqual(request(client, b'A'), b'X')
			probe(directory, "after-failure")
			process.kill()
			self.assertEqual(process.wait(timeout=5), -signal.SIGKILL)
			probe(directory, "after-coordinator-death")
			with guard.locked_guard(path) as lock:
				self.assertTrue(lock.is_armed())
			restarted, retry, _, retry_dir = start("after-death-retry", path)
			self.assertEqual(request(retry, b'A'), b'X')
			self.assertEqual(request(retry, b'S'), b'R')
			self.assertEqual(request(retry, b'A'), b'X')
			self.assertFalse((retry_dir / "events").exists())
			self.assertEqual((directory / "events").read_text().splitlines(), ["gui"])
			probe(directory, "after-retry")

			process, client, path, directory = start("lost-before")
			client.close()
			self.assertEqual(process.wait(timeout=5), 0)
			self.assertEqual((path / "state").read_bytes(), b"READY\n")
			self.assertFalse((directory / "events").exists())
			restarted, retry, _, retry_dir = start("lost-before-retry", path)
			self.assertEqual(request(retry, b'A'), b'X')
			self.assertFalse((retry_dir / "events").exists())

			process, client, path, directory = start("lost-reply")
			self.assertEqual(request(client, b'S'), b'R')
			client.sendall(b'A')
			client.close()
			wait_for(directory / "gui-started")
			self.assertIn(process.wait(timeout=5), (0, 125))
			self.assertEqual((path / "state").read_bytes(), b"ARMED\n")
			probe(directory, "lost-reply-alive")
			restarted, retry, _, retry_dir = start("lost-reply-retry", path)
			self.assertEqual(request(retry, b'S'), b'R')
			self.assertEqual(request(retry, b'A'), b'X')
			self.assertFalse((retry_dir / "events").exists())
			self.assertEqual((directory / "events").read_text().splitlines(), ["gui"])
		finally:
			for process, client, log in sessions:
				client.close()
				try:
					process.wait(timeout=5)
				except subprocess.TimeoutExpired:
					process.kill()
					process.wait(timeout=5)
				log.close()
			for directory, process in gui_roots:
				(directory / "stop-gui").touch()
				if (directory / "gui-pid").exists():
					deadline = time.monotonic() + 5
					while not (directory / "gui-ended").exists() and time.monotonic() < deadline:
						time.sleep(0.01)
					if not (directory / "gui-ended").exists():
						gui_pid = int((directory / "gui-pid").read_text())
						try:
							if os.getpgid(gui_pid) == process.pid:
								os.kill(gui_pid, signal.SIGKILL)
						except ProcessLookupError:
							pass

	def test_simulated_coordinator_fault_can_arrive_after_last_check(self):
		root = Path(self.temp.name)
		gui_code = (
			"from pathlib import Path\n"
			"import os,sys,time\n"
			"root = Path(sys.argv[1])\n"
			"(root / 'gui-pid').write_text(str(os.getpid()))\n"
			"(root / 'gui-started').touch()\n"
			"deadline = time.monotonic() + 30\n"
			"while root.exists() and not (root / 'stop-gui').exists() and time.monotonic() < deadline:\n"
			" if (root / 'probe').exists(): (root / 'active').write_text((root / 'probe').read_text())\n"
			" time.sleep(0.01)\n"
			"if root.exists(): (root / 'gui-ended').touch()\n"
		)
		coordinator_code = (
			"from pathlib import Path\n"
			"import select,socket,subprocess,sys,time\n"
			"boot_fd, gui_fd, tools, guard, root, child = sys.argv[1:]\n"
			"root = Path(root)\n"
			"sys.path.insert(0, tools)\n"
			"import egl_trial_guard as g\n"
			"def wait_for(name):\n"
			" deadline = time.monotonic() + 10\n"
			" while not (root / name).exists():\n"
			"  if time.monotonic() >= deadline: raise TimeoutError(name)\n"
			"  time.sleep(0.01)\n"
			"with socket.socket(fileno=int(boot_fd)) as boot, socket.socket(fileno=int(gui_fd)) as gui:\n"
			" if boot.recv(1) != b'S': raise ValueError('missing boot success')\n"
			" boot.sendall(b'R')\n"
			" if gui.recv(1) != b'A': raise ValueError('missing GUI request')\n"
			" (root / 'before-drain').touch()\n"
			" wait_for('release-drain')\n"
			" readable, _, _ = select.select([boot], [], [], 0)\n"
			" if readable:\n"
			"  if boot.recv(1) != b'F': raise ValueError('unexpected boot message')\n"
			"  boot.sendall(b'F')\n"
			"  gui.sendall(b'X')\n"
			"  sys.exit(0)\n"
			" (root / 'drained').touch()\n"
			" wait_for('release-start')\n"
			" with g.locked_guard(guard) as lock:\n"
			"  lock.arm()\n"
			"  subprocess.Popen([sys.executable, '-c', child, str(root)], stdin=subprocess.DEVNULL, "
			"stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
			"  gui.sendall(b'G')\n"
			"  if boot.recv(1) != b'F': raise ValueError('missing boot failure')\n"
			"  boot.sendall(b'F')\n"
			"  if gui.recv(1) != b'A': raise ValueError('missing GUI retry')\n"
			"  gui.sendall(b'X')\n"
		)

		def wait_for(path):
			deadline = time.monotonic() + 5
			while not path.exists():
				self.assertLess(time.monotonic(), deadline, "timed out waiting for " + path.name)
				time.sleep(0.01)

		for timing in ("before", "after"):
			with self.subTest(timing=timing):
				directory = root / ("fault-" + timing)
				directory.mkdir()
				path = directory / "guard"
				guard.provision(path)
				boot_client, boot_server = socket.socketpair()
				gui_client, gui_server = socket.socketpair()
				boot_client.settimeout(5)
				gui_client.settimeout(5)
				with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
					try:
						process = subprocess.Popen(
							[sys.executable, "-c", coordinator_code, str(boot_server.fileno()),
								str(gui_server.fileno()), str(TOOLS), str(path), str(directory), gui_code],
							pass_fds=(boot_server.fileno(), gui_server.fileno()), start_new_session=True,
							stdout=log, stderr=log,
						)
					except OSError:
						boot_client.close()
						gui_client.close()
						raise
					finally:
						boot_server.close()
						gui_server.close()
					try:
						boot_client.sendall(b'S')
						self.assertEqual(boot_client.recv(1), b'R')
						gui_client.sendall(b'A')
						wait_for(directory / "before-drain")
						if timing == "before":
							boot_client.sendall(b'F')
							(directory / "release-drain").touch()
							self.assertEqual(boot_client.recv(1), b'F')
							self.assertEqual(gui_client.recv(1), b'X')
							self.assertEqual(process.wait(timeout=5), 0)
							self.assertEqual((path / "state").read_bytes(), b"READY\n")
							self.assertFalse((directory / "gui-started").exists())
						else:
							(directory / "release-drain").touch()
							wait_for(directory / "drained")
							boot_client.sendall(b'F')
							self.assertFalse(select.select([boot_client], [], [], 0)[0])
							self.assertFalse((directory / "gui-started").exists())
							self.assertEqual((path / "state").read_bytes(), b"READY\n")
							(directory / "release-start").touch()
							self.assertEqual(gui_client.recv(1), b'G')
							self.assertEqual(boot_client.recv(1), b'F')
							wait_for(directory / "gui-started")
							(directory / "probe").write_text("after-fault")
							deadline = time.monotonic() + 5
							while not (directory / "active").exists() or (directory / "active").read_text() != "after-fault":
								self.assertLess(time.monotonic(), deadline, "simulated GUI did not respond")
								time.sleep(0.01)
							gui_client.sendall(b'A')
							self.assertEqual(gui_client.recv(1), b'X')
							self.assertEqual(process.wait(timeout=5), 0)
							self.assertEqual((path / "state").read_bytes(), b"ARMED\n")
					finally:
						boot_client.close()
						gui_client.close()
						if process.poll() is None:
							process.kill()
							process.wait(timeout=5)
						if process.returncode not in (0, -signal.SIGKILL):
							log.seek(0)
							print(log.read(), file=sys.stderr)
						(directory / "stop-gui").touch()
						if (directory / "gui-pid").exists():
							deadline = time.monotonic() + 5
							while not (directory / "gui-ended").exists() and time.monotonic() < deadline:
								time.sleep(0.01)
							if not (directory / "gui-ended").exists():
								gui_pid = int((directory / "gui-pid").read_text())
								try:
									if os.getpgid(gui_pid) == process.pid:
										os.kill(gui_pid, signal.SIGKILL)
								except ProcessLookupError:
									pass

	def test_simulated_post_approval_fault_cancels_direct_child_but_not_descendant(self):
		root = Path(self.temp.name)
		descendant_code = (
			"from pathlib import Path\n"
			"import os,sys,time\n"
			"root = Path(sys.argv[1])\n"
			"(root / 'descendant-pid').write_text(str(os.getpid()))\n"
			"(root / 'descendant-started').touch()\n"
			"deadline = time.monotonic() + 30\n"
			"while root.exists() and not (root / 'stop-descendant').exists() and time.monotonic() < deadline:\n"
			" if (root / 'probe').exists(): (root / 'active').write_text((root / 'probe').read_text())\n"
			" time.sleep(0.01)\n"
			"if root.exists(): (root / 'descendant-ended').touch()\n"
		)
		gui_code = (
			"from pathlib import Path\n"
			"import os,signal,subprocess,sys,time\n"
			"root, mode, descendant = sys.argv[1:]\n"
			"root = Path(root)\n"
			"if mode == 'ignore': signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
			"(root / 'gui-pid').write_text(str(os.getpid()))\n"
			"subprocess.Popen([sys.executable, '-c', descendant, str(root)], stdin=subprocess.DEVNULL, "
			"stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
			"fd = int(os.environ['E2EGL_CONFIRM_FD'])\n"
			"os.write(fd, b'\\x01')\n"
			"assert os.read(int(os.environ['E2EGL_ACK_FD']), 1) == b'\\x06'\n"
			"(root / 'gui-ready').touch()\n"
			"time.sleep(30)\n"
		)

		def wait_for(path):
			deadline = time.monotonic() + 8
			while not path.exists():
				self.assertLess(time.monotonic(), deadline, "timed out waiting for " + path.name)
				time.sleep(0.01)

		def write_fifo(path):
			deadline = time.monotonic() + 5
			while True:
				try:
					fd = os.open(path, os.O_WRONLY | os.O_NONBLOCK)
					break
				except OSError as error:
					if error.errno != errno.ENXIO or time.monotonic() >= deadline:
						raise
					time.sleep(0.01)
			try:
				self.assertEqual(os.write(fd, b"\x01"), 1)
			finally:
				os.close(fd)

		def probe(directory, token):
			(directory / "probe").write_text(token)
			deadline = time.monotonic() + 5
			while not (directory / "active").exists() or (directory / "active").read_text() != token:
				self.assertLess(time.monotonic(), deadline, "simulated descendant did not respond")
				time.sleep(0.01)

		for mode in ("cooperative", "ignore"):
			with self.subTest(mode=mode):
				directory = root / ("revocation-" + mode)
				directory.mkdir()
				state = directory / "supervisor-state"
				state.mkdir(mode=0o700)
				path = directory / "guard"
				guard.provision(path)
				env = os.environ.copy()
				env["E2EGL_SUPERVISOR_STATE_DIR"] = str(state)
				with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
					process = subprocess.Popen(
						[sys.executable, str(WRAPPER), str(path), "--", sys.executable, str(SUPERVISOR),
							"--manual-confirm", "10", sys.executable, "-c", gui_code,
							str(directory), mode, descendant_code],
						stdout=log, stderr=log, env=env, start_new_session=True,
					)
					try:
						wait_for(directory / "gui-ready")
						wait_for(directory / "descendant-started")
						wait_for(state / "approve")
						gui_pid = int((directory / "gui-pid").read_text())
						descendant_pid = int((directory / "descendant-pid").read_text())
						self.assertEqual(os.getpgid(gui_pid), process.pid)
						self.assertEqual(os.getpgid(descendant_pid), process.pid)
						write_fifo(state / "approve")
						wait_for(state / "confirmed")
						probe(directory, "before-fault")

						write_fifo(state / "cancel")
						status = process.wait(timeout=8)
						log.seek(0)
						output = log.read()
						self.assertEqual(status, 124, output)
						self.assertIn("Manual cancellation requested", output)
						if mode == "ignore":
							self.assertIn("Child did not stop after SIGTERM; sending SIGKILL", output)
						else:
							self.assertNotIn("Child did not stop after SIGTERM", output)
						with self.assertRaises(ProcessLookupError):
							os.kill(gui_pid, 0)
						probe(directory, "after-fault")
						with guard.locked_guard(path) as lock:
							self.assertTrue(lock.is_armed())
						retry_event = directory / "retry-gui"
						retry = subprocess.run(
							[sys.executable, str(WRAPPER), str(path), "--", sys.executable, "-c",
								"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(retry_event)],
							capture_output=True, text=True, timeout=5,
						)
						self.assertEqual(retry.returncode, 125, retry.stderr)
						self.assertIn("guard is armed", retry.stderr)
						self.assertFalse(retry_event.exists())
						probe(directory, "after-retry")
					finally:
						(directory / "stop-descendant").touch()
						if process.poll() is None:
							try:
								if os.getpgid(process.pid) == process.pid:
									os.killpg(process.pid, signal.SIGKILL)
							except ProcessLookupError:
								pass
							process.wait(timeout=5)
						if process.returncode not in (124, -signal.SIGKILL):
							log.seek(0)
							print(log.read(), file=sys.stderr)
						if (directory / "descendant-pid").exists():
							deadline = time.monotonic() + 5
							while not (directory / "descendant-ended").exists() and time.monotonic() < deadline:
								time.sleep(0.01)
						for pid_file in (directory / "gui-pid", directory / "descendant-pid"):
							if pid_file.exists():
								pid = int(pid_file.read_text())
								try:
									if os.getpgid(pid) == process.pid:
										os.kill(pid, signal.SIGKILL)
								except ProcessLookupError:
									pass

	def test_simulated_process_group_does_not_contain_new_session(self):
		root = Path(self.temp.name)
		descendant_code = (
			"from pathlib import Path\n"
			"import os,signal,sys,time\n"
			"root, mode = Path(sys.argv[1]), sys.argv[2]\n"
			"if mode == 'escaped': os.setsid()\n"
			"def terminated(signum, frame):\n"
			" (root / 'descendant-terminated').touch()\n"
			" raise SystemExit(0)\n"
			"signal.signal(signal.SIGTERM, terminated)\n"
			"(root / 'descendant-pid').write_text(str(os.getpid()))\n"
			"(root / 'descendant-started').touch()\n"
			"try:\n"
			" deadline = time.monotonic() + 30\n"
			" while root.exists() and not (root / 'stop-descendant').exists() and time.monotonic() < deadline:\n"
			"  if (root / 'probe').exists(): (root / 'active').write_text((root / 'probe').read_text())\n"
			"  time.sleep(0.01)\n"
			"finally:\n"
			" if root.exists(): (root / 'descendant-ended').touch()\n"
		)
		gui_code = (
			"from pathlib import Path\n"
			"import os,subprocess,sys,time\n"
			"root, mode, descendant = Path(sys.argv[1]), sys.argv[2], sys.argv[3]\n"
			"(root / 'gui-pid').write_text(str(os.getpid()))\n"
			"subprocess.Popen([sys.executable, '-c', descendant, str(root), mode], stdin=subprocess.DEVNULL, "
			"stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
			"time.sleep(30)\n"
		)

		def wait_for(path):
			deadline = time.monotonic() + 8
			while not path.exists():
				self.assertLess(time.monotonic(), deadline, "timed out waiting for " + path.name)
				time.sleep(0.01)

		def probe(directory, token):
			(directory / "probe").write_text(token)
			deadline = time.monotonic() + 5
			while not (directory / "active").exists() or (directory / "active").read_text() != token:
				self.assertLess(time.monotonic(), deadline, "simulated descendant did not respond")
				time.sleep(0.01)

		for mode in ("group", "escaped"):
			with self.subTest(mode=mode):
				directory = root / ("containment-" + mode)
				directory.mkdir()
				path = directory / "guard"
				guard.provision(path)
				with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
					process = subprocess.Popen(
						[sys.executable, str(WRAPPER), str(path), "--", sys.executable, "-c",
							gui_code, str(directory), mode, descendant_code],
						stdout=log, stderr=log, start_new_session=True,
					)
					try:
						wait_for(directory / "descendant-started")
						gui_pid = int((directory / "gui-pid").read_text())
						descendant_pid = int((directory / "descendant-pid").read_text())
						self.assertEqual(os.getpgid(process.pid), process.pid)
						self.assertEqual(os.getsid(process.pid), process.pid)
						self.assertEqual(os.getpgid(gui_pid), process.pid)
						expected_group = process.pid if mode == "group" else descendant_pid
						self.assertEqual(os.getpgid(descendant_pid), expected_group)
						self.assertEqual(os.getsid(descendant_pid), expected_group)
						probe(directory, "before-group-signal")

						os.killpg(process.pid, signal.SIGTERM)
						self.assertEqual(process.wait(timeout=5), -signal.SIGTERM)
						if mode == "group":
							wait_for(directory / "descendant-terminated")
							wait_for(directory / "descendant-ended")
						else:
							probe(directory, "after-group-signal")
							self.assertFalse((directory / "descendant-terminated").exists())
						with guard.locked_guard(path) as lock:
							self.assertTrue(lock.is_armed())
						retry_event = directory / "retry-gui"
						retry = subprocess.run(
							[sys.executable, str(WRAPPER), str(path), "--", sys.executable, "-c",
								"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(retry_event)],
							capture_output=True, text=True, timeout=5,
						)
						self.assertEqual(retry.returncode, 125, retry.stderr)
						self.assertIn("guard is armed", retry.stderr)
						self.assertFalse(retry_event.exists())
						if mode == "escaped":
							probe(directory, "after-retry")
					finally:
						(directory / "stop-descendant").touch()
						if process.poll() is None:
							try:
								if os.getpgid(process.pid) == process.pid and os.getsid(process.pid) == process.pid:
									os.killpg(process.pid, signal.SIGKILL)
							except ProcessLookupError:
								pass
							process.wait(timeout=5)
						if process.returncode not in (-signal.SIGTERM, -signal.SIGKILL):
							log.seek(0)
							print(log.read(), file=sys.stderr)
						if (directory / "descendant-pid").exists():
							deadline = time.monotonic() + 5
							while not (directory / "descendant-ended").exists() and time.monotonic() < deadline:
								time.sleep(0.01)
						for pid_file, escaped in ((directory / "gui-pid", False),
							(directory / "descendant-pid", mode == "escaped")):
							if pid_file.exists():
								pid = int(pid_file.read_text())
								expected_group = pid if escaped else process.pid
								try:
									if os.getpgid(pid) == expected_group and os.getsid(pid) == expected_group:
										os.kill(pid, signal.SIGKILL)
								except ProcessLookupError:
									pass

	def test_simulated_cgroup_snapshot_misses_late_member_and_migration(self):
		process_code = (
			"import sys\n"
			"print('ready', flush=True)\n"
			"for line in sys.stdin:\n"
			" print(line.strip(), flush=True)\n"
		)

		def receive(process, expected):
			readable, _, _ = select.select([process.stdout], [], [], 5)
			self.assertTrue(readable, "simulated process did not respond")
			self.assertEqual(process.stdout.readline().strip(), expected)

		def start(processes):
			process = subprocess.Popen(
				[sys.executable, "-u", "-c", process_code],
				stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
			)
			processes.append(process)
			receive(process, "ready")
			return process

		def probe(process):
			process.stdin.write("alive\n")
			process.stdin.flush()
			receive(process, "alive")

		for mode in ("late-member", "migration"):
			with self.subTest(mode=mode):
				path = Path(self.temp.name) / ("snapshot-" + mode)
				guard.provision(path)
				with guard.locked_guard(path) as lock:
					lock.arm()
				processes = []
				try:
					gui = start(processes)
					members = {gui.pid: gui}
					if mode == "late-member":
						snapshot = list(members.values())
						survivor = start(processes)
						members[survivor.pid] = survivor
					else:
						survivor = members.pop(gui.pid)
						snapshot = list(members.values())

					for process in snapshot:
						process.terminate()
						process.wait(timeout=5)
						members.pop(process.pid)
					self.assertEqual(members, {survivor.pid: survivor} if mode == "late-member" else {})
					probe(survivor)
					with guard.locked_guard(path) as lock:
						self.assertTrue(lock.is_armed())
					retry_event = Path(self.temp.name) / ("snapshot-retry-" + mode)
					retry = subprocess.run(
						[sys.executable, str(WRAPPER), str(path), "--", sys.executable, "-c",
							"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(retry_event)],
						capture_output=True, text=True, timeout=5,
					)
					self.assertEqual(retry.returncode, 125, retry.stderr)
					self.assertIn("guard is armed", retry.stderr)
					self.assertFalse(retry_event.exists())
					probe(survivor)
				finally:
					for process in processes:
						if process.poll() is None:
							process.kill()
						process.communicate(timeout=5)

	def test_simulated_pid_reuse_after_identity_check_targets_wrong_process(self):
		for timing, expected in (("no-reuse", "graphics"), ("before-check", None), ("after-check", "unrelated")):
			with self.subTest(timing=timing):
				path = Path(self.temp.name) / ("pid-reuse-" + timing)
				guard.provision(path)
				with guard.locked_guard(path) as lock:
					lock.arm()

				pid = 401
				registry = {pid: "graphics"}
				snapshot_identity = registry[pid]
				signal_by_pid = mock.Mock(side_effect=registry.pop)
				if timing == "before-check":
					registry[pid] = "unrelated"
				identity_matches = registry.get(pid) == snapshot_identity
				if timing == "after-check":
					registry[pid] = "unrelated"
				stopped = signal_by_pid(pid) if identity_matches else None

				self.assertEqual(stopped, expected)
				if timing == "before-check":
					signal_by_pid.assert_not_called()
					self.assertEqual(registry[pid], "unrelated")
				else:
					signal_by_pid.assert_called_once_with(pid)
					self.assertNotIn(pid, registry)
				with guard.locked_guard(path) as lock:
					self.assertTrue(lock.is_armed())
				retry_event = Path(self.temp.name) / ("pid-reuse-retry-" + timing)
				retry = subprocess.run(
					[sys.executable, str(WRAPPER), str(path), "--", sys.executable, "-c",
						"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(retry_event)],
					capture_output=True, text=True, timeout=5,
				)
				self.assertEqual(retry.returncode, 125, retry.stderr)
				self.assertIn("guard is armed", retry.stderr)
				self.assertFalse(retry_event.exists())

	@unittest.skipUnless(sys.platform.startswith("linux"), "requires Linux child subreaper")
	def test_subreaper_adopts_but_does_not_stop_new_session_descendant(self):
		code = (
			"import ctypes,os,select,time\n"
			"libc = ctypes.CDLL(None, use_errno=True)\n"
			"if libc.prctl(36, 1, 0, 0, 0) != 0:\n"
			" raise OSError(ctypes.get_errno(), 'PR_SET_CHILD_SUBREAPER failed')\n"
			"ready_r, ready_w = os.pipe()\n"
			"release_r, release_w = os.pipe()\n"
			"finish_r, finish_w = os.pipe()\n"
			"report_r, report_w = os.pipe()\n"
			"intermediate = os.fork()\n"
			"if intermediate == 0:\n"
			" child = os.fork()\n"
			" if child == 0:\n"
			"  os.setsid()\n"
			"  os.write(ready_w, ('%d %d %d' % (os.getpid(), os.getppid(), os.getsid(0))).encode())\n"
			"  if not select.select([finish_r], [], [], 8)[0]: os._exit(10)\n"
			"  os.read(finish_r, 1)\n"
			"  os.write(report_w, ('%d %d' % (os.getpid(), os.getppid())).encode())\n"
			"  os._exit(0)\n"
			" if not select.select([release_r], [], [], 8)[0]: os._exit(11)\n"
			" os.read(release_r, 1)\n"
			" os._exit(0)\n"
			"def read_event(fd):\n"
			" if not select.select([fd], [], [], 5)[0]: raise TimeoutError('child event missing')\n"
			" return tuple(map(int, os.read(fd, 128).split()))\n"
			"child, initial_parent, session = read_event(ready_r)\n"
			"assert initial_parent == intermediate and session == child\n"
			"os.write(release_w, b'x')\n"
			"assert os.waitpid(intermediate, 0) == (intermediate, 0)\n"
			"os.write(finish_w, b'x')\n"
			"assert read_event(report_r) == (child, os.getpid())\n"
			"assert os.waitpid(child, 0) == (child, 0)\n"
			"print('adopted and reaped')\n"
		)
		result = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, timeout=20)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(result.stdout.strip(), "adopted and reaped")

	@unittest.skipUnless(sys.platform.startswith("linux"), "requires Linux child subreaper")
	def test_guard_stays_armed_when_subreaper_dies_with_adopted_descendant(self):
		code = (
			"from pathlib import Path\n"
			"import ctypes,os,signal,sys,time\n"
			"root = Path(sys.argv[1])\n"
			"libc = ctypes.CDLL(None, use_errno=True)\n"
			"if libc.prctl(36, 1, 0, 0, 0) != 0:\n"
			" raise OSError(ctypes.get_errno(), 'PR_SET_CHILD_SUBREAPER failed')\n"
			"supervisor = os.getpid()\n"
			"(root / 'subreaper-pid').write_text(str(supervisor))\n"
			"intermediate = os.fork()\n"
			"if intermediate == 0:\n"
			" child = os.fork()\n"
			" if child: os._exit(0)\n"
			" os.setsid()\n"
			" try:\n"
			"  deadline = time.monotonic() + 30\n"
			"  while root.exists() and not (root / 'stop').exists() and time.monotonic() < deadline:\n"
			"   parent = os.getppid()\n"
			"   if parent == supervisor and not (root / 'adopted').exists():\n"
			"    (root / 'adopted.tmp').write_text('%d %d' % (os.getpid(), parent))\n"
			"    os.replace(root / 'adopted.tmp', root / 'adopted')\n"
			"   if (root / 'probe').exists():\n"
			"    token = (root / 'probe').read_text()\n"
			"    if token: (root / 'active').write_text('%s %d' % (token, parent))\n"
			"   time.sleep(0.01)\n"
			" finally:\n"
			"  if root.exists(): (root / 'ended').touch()\n"
			" os._exit(0)\n"
			"assert os.waitpid(intermediate, 0) == (intermediate, 0)\n"
			"deadline = time.monotonic() + 30\n"
			"while not (root / 'crash').exists() and time.monotonic() < deadline: time.sleep(0.01)\n"
			"if not (root / 'crash').exists(): raise TimeoutError('no crash request')\n"
			"os.kill(os.getpid(), signal.SIGKILL)\n"
		)
		root = Path(self.temp.name)

		def wait_for(path):
			deadline = time.monotonic() + 8
			while not path.exists():
				self.assertLess(time.monotonic(), deadline, "timed out waiting for " + path.name)
				time.sleep(0.01)

		def probe(token):
			(root / "probe").write_text(token)
			deadline = time.monotonic() + 5
			while time.monotonic() < deadline:
				if (root / "active").exists():
					parts = (root / "active").read_text().split()
					if len(parts) == 2 and parts[0] == token:
						return int(parts[1])
				time.sleep(0.01)
			self.fail("adopted descendant did not respond to " + token)

		with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			process = subprocess.Popen(
				[sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c", code, str(root)],
				stdout=log, stderr=log,
			)
			try:
				wait_for(root / "adopted")
				supervisor = int((root / "subreaper-pid").read_text())
				child, parent = map(int, (root / "adopted").read_text().split())
				self.assertNotEqual(child, supervisor)
				self.assertEqual(parent, supervisor)
				self.assertEqual(probe("before-crash"), supervisor)
				(root / "crash").touch()
				status = process.wait(timeout=8)
				log.seek(0)
				self.assertEqual(status, 128 + signal.SIGKILL, log.read())
				self.assertNotEqual(probe("after-crash"), supervisor)
				with guard.locked_guard(self.path) as lock:
					self.assertTrue(lock.is_armed())
				retry_event = root / "subreaper-retry"
				retry = subprocess.run(
					[sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c",
						"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(retry_event)],
					capture_output=True, text=True, timeout=5,
				)
				self.assertEqual(retry.returncode, 125, retry.stderr)
				self.assertIn("guard is armed", retry.stderr)
				self.assertFalse(retry_event.exists())
				self.assertNotEqual(probe("after-retry"), supervisor)
			finally:
				(root / "stop").touch()
				(root / "crash").touch()
				if process.poll() is None:
					process.kill()
					process.wait(timeout=5)
				if (root / "adopted").exists():
					wait_for(root / "ended")

	@unittest.skipUnless(sys.platform.startswith("linux"), "requires Linux parent-death signals")
	def test_parent_death_signal_depends_on_installation_before_death(self):
		child_code = (
			"from pathlib import Path\n"
			"import ctypes,os,signal,sys,time\n"
			"root, mode = Path(sys.argv[1]), sys.argv[2]\n"
			"os.setsid()\n"
			"def on_death(signum, frame):\n"
			" (root / 'death-signal').touch()\n"
			" raise SystemExit(0)\n"
			"signal.signal(signal.SIGTERM, on_death)\n"
			"try:\n"
			" (root / 'started').touch()\n"
			" deadline = time.monotonic() + 30\n"
			" if mode == 'late':\n"
			"  while not (root / 'arm').exists() and time.monotonic() < deadline: time.sleep(0.01)\n"
			"  if not (root / 'arm').exists(): raise TimeoutError('no arm request')\n"
			" libc = ctypes.CDLL(None, use_errno=True)\n"
			" if libc.prctl(1, signal.SIGTERM, 0, 0, 0) != 0:\n"
			"  raise OSError(ctypes.get_errno(), 'PR_SET_PDEATHSIG failed')\n"
			" (root / 'parent-at-arm').write_text(str(os.getppid()))\n"
			" (root / 'armed').touch()\n"
			" while root.exists() and not (root / 'stop').exists() and time.monotonic() < deadline:\n"
			"  if (root / 'probe').exists():\n"
			"   token = (root / 'probe').read_text()\n"
			"   if token: (root / 'active').write_text(token)\n"
			"  time.sleep(0.01)\n"
			"finally:\n"
			" if root.exists(): (root / 'ended').touch()\n"
		)
		parent_code = (
			"from pathlib import Path\n"
			"import os,signal,subprocess,sys,time\n"
			"root, mode, child = Path(sys.argv[1]), sys.argv[2], sys.argv[3]\n"
			"(root / 'parent-pid').write_text(str(os.getpid()))\n"
			"subprocess.Popen([sys.executable, '-c', child, str(root), mode], stdin=subprocess.DEVNULL)\n"
			"deadline = time.monotonic() + 30\n"
			"while not (root / 'crash').exists() and time.monotonic() < deadline: time.sleep(0.01)\n"
			"if not (root / 'crash').exists(): raise TimeoutError('no crash request')\n"
			"os.kill(os.getpid(), signal.SIGKILL)\n"
		)

		def wait_for(path):
			deadline = time.monotonic() + 8
			while not path.exists():
				self.assertLess(time.monotonic(), deadline, "timed out waiting for " + path.name)
				time.sleep(0.01)

		def probe(root, token):
			(root / "probe").write_text(token)
			deadline = time.monotonic() + 5
			while time.monotonic() < deadline:
				if (root / "active").exists() and (root / "active").read_text() == token:
					return
				time.sleep(0.01)
			self.fail("simulated child did not respond to " + token)

		for mode in ("early", "late"):
			with self.subTest(mode=mode):
				root = Path(self.temp.name) / ("parent-death-" + mode)
				root.mkdir()
				path = root / "guard"
				guard.provision(path)
				with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
					process = subprocess.Popen(
						[sys.executable, str(WRAPPER), str(path), "--", sys.executable, "-c",
							parent_code, str(root), mode, child_code],
						stdout=log, stderr=log,
					)
					try:
						wait_for(root / ("armed" if mode == "early" else "started"))
						parent = int((root / "parent-pid").read_text())
						if mode == "early":
							self.assertEqual(int((root / "parent-at-arm").read_text()), parent)
						self.assertFalse((root / "death-signal").exists())
						(root / "crash").touch()
						status = process.wait(timeout=8)
						log.seek(0)
						self.assertEqual(status, 128 + signal.SIGKILL, log.read())
						if mode == "early":
							wait_for(root / "death-signal")
							wait_for(root / "ended")
						else:
							(root / "arm").touch()
							wait_for(root / "armed")
							self.assertNotEqual(int((root / "parent-at-arm").read_text()), parent)
							probe(root, "after-late-arm")
							self.assertFalse((root / "death-signal").exists())
						with guard.locked_guard(path) as lock:
							self.assertTrue(lock.is_armed())
						retry_event = root / "retry"
						retry = subprocess.run(
							[sys.executable, str(WRAPPER), str(path), "--", sys.executable, "-c",
								"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(retry_event)],
							capture_output=True, text=True, timeout=5,
						)
						self.assertEqual(retry.returncode, 125, retry.stderr)
						self.assertIn("guard is armed", retry.stderr)
						self.assertFalse(retry_event.exists())
						if mode == "late":
							probe(root, "after-retry")
					finally:
						(root / "stop").touch()
						(root / "arm").touch()
						(root / "crash").touch()
						if process.poll() is None:
							process.kill()
							process.wait(timeout=5)
						if (root / "started").exists():
							wait_for(root / "ended")

	def test_lost_trial_selector_can_bypass_armed_guard(self):
		root = Path(self.temp.name)
		selector = root / "trial-selected"
		events = root / "selector-events"
		init_code = (
			"from pathlib import Path\n"
			"import subprocess,sys\n"
			"selection, marker, policy, startup, guard, events = sys.argv[1:]\n"
			"trial = selection == 'fixed' or Path(marker).exists()\n"
			"gui = \"from pathlib import Path; import sys; \""
			" + \"f=Path(sys.argv[1]).open('a'); f.write('gui\\\\n'); f.close()\"\n"
			"if trial:\n"
			" decision = subprocess.run([sys.executable, policy, guard], capture_output=True, text=True)\n"
			" if decision.returncode != 0 or decision.stdout != 'OMIT_BOOTLOGO\\n':\n"
			"  sys.stderr.write(decision.stderr)\n"
			"  sys.exit(125)\n"
			" sys.exit(subprocess.run([sys.executable, startup, guard, '--', sys.executable, "
			"'-c', gui, events]).returncode)\n"
			"with Path(events).open('a') as f: f.write('console\\nvideo\\nbootlogo\\ngui\\n')\n"
		)

		def start(selection, path):
			return subprocess.run(
				[sys.executable, "-c", init_code, selection, str(selector), str(BOOT_POLICY),
					str(EXPERIMENTAL_START), str(path), str(events)],
				capture_output=True, text=True, timeout=8,
			)

		selector.touch()
		result = start("marker", self.path)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["gui"])
		self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")

		selector.unlink()
		result = start("marker", self.path)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["gui", "console", "video", "bootlogo", "gui"])
		self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")

		result = start("fixed", self.path)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["gui", "console", "video", "bootlogo", "gui"])
		result = start("fixed", root / "missing-guard")
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("[EGL boot policy]", result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["gui", "console", "video", "bootlogo", "gui"])

	def test_experimental_boot_policy_omits_for_ready_and_armed(self):
		request = Path(self.temp.name) / "one-shot-request"
		request.touch()
		env = os.environ.copy()
		env["EGL_TRIAL_REQUEST"] = str(request)
		command = [sys.executable, str(BOOT_POLICY), str(self.path)]
		result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(result.stdout.strip(), "OMIT_BOOTLOGO")
		self.assertEqual((self.path / "state").read_bytes(), b"READY\n")

		with guard.locked_guard(self.path) as lock:
			lock.arm()
		request.unlink()
		env.pop("EGL_TRIAL_REQUEST")
		result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(result.stdout.strip(), "OMIT_BOOTLOGO")
		self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")

	def test_experimental_boot_policy_refuses_uncertain_guard(self):
		root = Path(self.temp.name)
		for state in ("missing", "invalid", "busy"):
			with self.subTest(state=state):
				path = root / ("policy-guard-" + state)
				if state != "missing":
					guard.provision(path)
				if state == "invalid":
					(path / "state").write_text("invalid\n", encoding="ascii")
				command = [sys.executable, str(BOOT_POLICY), str(path)]
				if state == "busy":
					with guard.locked_guard(path):
						result = subprocess.run(command, capture_output=True, text=True, timeout=5)
				else:
					result = subprocess.run(command, capture_output=True, text=True, timeout=5)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("[EGL boot policy]", result.stderr)
				self.assertEqual(result.stdout, "")

	def test_experimental_start_remains_guarded_without_one_shot_request(self):
		root = Path(self.temp.name)
		request = root / "one-shot-request"
		request.touch()
		events = root / "events"
		gui = (
			"from pathlib import Path\n"
			"import os,sys\n"
			"assert os.environ.get('E2EGL_GUARDED_SINGLE_PASS') == '1'\n"
			"assert Path(sys.argv[1]).read_bytes() == b'ARMED\\n'\n"
			"with Path(sys.argv[2]).open('a') as events: events.write('gui\\n')\n"
		)
		command = [
			sys.executable, str(EXPERIMENTAL_START), str(self.path), "--",
			sys.executable, "-c", gui, str(self.path / "state"), str(events),
		]
		env = os.environ.copy()
		env["EGL_TRIAL_REQUEST"] = str(request)
		result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=8)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["gui"])
		request.unlink()
		env.pop("EGL_TRIAL_REQUEST")
		result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=8)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)
		self.assertEqual(events.read_text().splitlines(), ["gui"])
		self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")

	def test_experimental_start_does_not_fallback_when_helpers_fail(self):
		root = Path(self.temp.name)
		tools = root / "isolated-tools"
		tools.mkdir()
		shutil.copy2(EXPERIMENTAL_START, tools / EXPERIMENTAL_START.name)
		events = root / "events"
		gui = "from pathlib import Path; import sys; Path(sys.argv[1]).touch()"
		command = [
			sys.executable, str(tools / EXPERIMENTAL_START.name), str(self.path), "--",
			sys.executable, "-c", gui, str(events),
		]
		result = subprocess.run(command, capture_output=True, text=True, timeout=8)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Boot policy failed", result.stderr)
		self.assertFalse(events.exists())

		(tools / BOOT_POLICY.name).write_text("print('ALLOW_BOOTLOGO')\n", encoding="utf-8")
		result = subprocess.run(command, capture_output=True, text=True, timeout=8)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Invalid boot policy decision", result.stderr)
		self.assertFalse(events.exists())

		shutil.copy2(BOOT_POLICY, tools / BOOT_POLICY.name)
		shutil.copy2(TOOLS / "egl_trial_guard.py", tools / "egl_trial_guard.py")
		result = subprocess.run(command, capture_output=True, text=True, timeout=8)
		self.assertNotEqual(result.returncode, 0, result.stderr)
		self.assertIn("egl_trial_guarded_launch.py", result.stderr)
		self.assertFalse(events.exists())
		self.assertEqual((self.path / "state").read_bytes(), b"READY\n")

	def test_experimental_start_rechecks_guard_after_policy(self):
		root = Path(self.temp.name)
		tools = root / "race-tools"
		tools.mkdir()
		for source in (EXPERIMENTAL_START, WRAPPER, TOOLS / "egl_trial_guard.py"):
			shutil.copy2(source, tools / source.name)
		(tools / BOOT_POLICY.name).write_text(
			"import sys\nimport egl_trial_guard as g\n"
			"with g.locked_guard(sys.argv[1]) as lock: lock.arm()\n"
			"print('OMIT_BOOTLOGO')\n",
			encoding="utf-8",
		)
		events = root / "race-events"
		gui = "from pathlib import Path; import sys; Path(sys.argv[1]).touch()"
		result = subprocess.run(
			[sys.executable, str(tools / EXPERIMENTAL_START.name), str(self.path), "--",
				sys.executable, "-c", gui, str(events)],
			capture_output=True, text=True, timeout=8,
		)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard is armed", result.stderr)
		self.assertFalse(events.exists())

	def test_experimental_start_loss_keeps_respawns_blocked(self):
		root = Path(self.temp.name)
		gui = (
			"from pathlib import Path\n"
			"import os,sys,time\n"
			"root = Path(sys.argv[1])\n"
			"with (root / 'events').open('a') as events: events.write('gui\\n')\n"
			"(root / 'gui-pid').write_text(str(os.getpid()))\n"
			"(root / 'wrapper-pid').write_text(str(os.getppid()))\n"
			"(root / 'gui-started').touch()\n"
			"deadline = time.monotonic() + 25\n"
			"while root.exists() and not (root / 'stop-gui').exists() and time.monotonic() < deadline:\n"
			" if (root / 'probe').exists(): (root / 'active').write_text((root / 'probe').read_text())\n"
			" time.sleep(0.01)\n"
			"if root.exists(): (root / 'gui-ended').touch()\n"
		)
		command = [
			sys.executable, str(EXPERIMENTAL_START), str(self.path), "--",
			sys.executable, "-c", gui, str(root),
		]

		def probe(token):
			(root / "probe").write_text(token)
			deadline = time.monotonic() + 5
			while not (root / "active").exists() or (root / "active").read_text() != token:
				self.assertLess(time.monotonic(), deadline, "simulated GUI did not respond")
				time.sleep(0.01)

		process = None
		with tempfile.TemporaryFile(mode="w+t", encoding="utf-8") as log:
			try:
				process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
				deadline = time.monotonic() + 8
				while not (root / "gui-started").exists():
					self.assertIsNone(process.poll(), "experimental startup exited before simulated GUI")
					self.assertLess(time.monotonic(), deadline, "simulated GUI did not start")
					time.sleep(0.01)
				wrapper_pid = int((root / "wrapper-pid").read_text())
				gui_pid = int((root / "gui-pid").read_text())
				self.assertEqual(os.getpgid(wrapper_pid), process.pid)
				self.assertEqual(os.getpgid(gui_pid), process.pid)
				self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")

				process.kill()
				self.assertEqual(process.wait(timeout=5), -signal.SIGKILL)
				probe("after-startup-loss")
				result = subprocess.run(command, capture_output=True, text=True, timeout=8)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("Guard is busy", result.stderr)
				self.assertEqual((root / "events").read_text().splitlines(), ["gui"])

				self.assertEqual(os.getpgid(wrapper_pid), process.pid)
				os.kill(wrapper_pid, signal.SIGKILL)
				deadline = time.monotonic() + 5
				while True:
					try:
						with guard.locked_guard(self.path) as lock:
							self.assertTrue(lock.is_armed())
						break
					except BlockingIOError:
						self.assertLess(time.monotonic(), deadline, "wrapper did not release its lock")
						time.sleep(0.01)
				probe("after-wrapper-loss")
				result = subprocess.run(command, capture_output=True, text=True, timeout=8)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertIn("guard is armed", result.stderr)
				self.assertEqual((root / "events").read_text().splitlines(), ["gui"])
				probe("after-retry")
				self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")
			finally:
				(root / "stop-gui").touch()
				if process is not None and process.poll() is None:
					os.killpg(process.pid, signal.SIGKILL)
					process.wait(timeout=5)
				if (root / "gui-started").exists():
					deadline = time.monotonic() + 5
					while not (root / "gui-ended").exists() and time.monotonic() < deadline:
						time.sleep(0.01)
					if not (root / "gui-ended").exists():
						gui_pid = int((root / "gui-pid").read_text())
						try:
							if os.getpgid(gui_pid) == process.pid:
								os.kill(gui_pid, signal.SIGKILL)
						except ProcessLookupError:
							pass

	def test_boot_check_cannot_track_forked_display_child(self):
		root = Path(self.temp.name)
		boot_code = (
			"from pathlib import Path\n"
			"import os,select,sys,time\n"
			"root = Path(sys.argv[1])\n"
			"if os.fork(): os._exit(0)\n"
			"(root / 'boot-child-started').touch()\n"
			"deadline = time.monotonic() + 20\n"
			"while root.exists() and time.monotonic() < deadline:\n"
			" if select.select([int(sys.argv[2])], [], [], 0.01)[0]: break\n"
			" if (root / 'probe-boot').exists(): (root / 'boot-child-active').touch()\n"
			"if root.exists(): (root / 'boot-child-ended').touch()\n"
		)
		trial_code = (
			"from pathlib import Path\n"
			"import sys,time\n"
			"root = Path(sys.argv[1])\n"
			"(root / 'probe-boot').touch()\n"
			"deadline = time.monotonic() + 5\n"
			"while not (root / 'boot-child-active').exists():\n"
			" if time.monotonic() >= deadline: raise RuntimeError('boot child did not respond')\n"
			" time.sleep(0.01)\n"
			"(root / 'trial-started').touch()\n"
		)
		command = [sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c", trial_code, str(root)]
		stop_read, stop_write = os.pipe()
		process = None
		try:
			with guard.locked_guard(self.path) as lock:
				lock.require_ready()
				process = subprocess.Popen(
					[sys.executable, "-c", boot_code, str(root), str(stop_read)],
					stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, pass_fds=(stop_read,),
				)
				os.close(stop_read)
				stop_read = -1
				self.assertEqual(process.wait(timeout=5), 0)
				deadline = time.monotonic() + 5
				while not (root / "boot-child-started").exists():
					self.assertLess(time.monotonic(), deadline, "forked boot child did not start")
					time.sleep(0.01)
				result = subprocess.run(command, capture_output=True, text=True, timeout=5)
				self.assertEqual(result.returncode, 125, result.stderr)
				self.assertFalse((root / "trial-started").exists())
			result = subprocess.run(command, capture_output=True, text=True, timeout=8)
			self.assertEqual(result.returncode, 0, result.stderr)
			self.assertTrue((root / "trial-started").exists())
			self.assertTrue((root / "boot-child-active").exists())
			(root / "boot-child-active").unlink()
			deadline = time.monotonic() + 5
			while not (root / "boot-child-active").exists():
				self.assertLess(time.monotonic(), deadline, "boot child stopped responding after trial startup")
				time.sleep(0.01)
			with guard.locked_guard(self.path) as lock:
				self.assertTrue(lock.is_armed())
		finally:
			if stop_read >= 0:
				os.close(stop_read)
			os.close(stop_write)
			if process is not None and process.poll() is None:
				process.kill()
				process.wait()
			if (root / "boot-child-started").exists():
				deadline = time.monotonic() + 5
				while not (root / "boot-child-ended").exists() and time.monotonic() < deadline:
					time.sleep(0.01)

	def test_simulated_respawns_stay_blocked_with_orphaned_child(self):
		root = Path(self.temp.name)
		child_code = (
			"from pathlib import Path\n"
			"import os,select,sys,time\n"
			"root = Path(sys.argv[1])\n"
			"(root / 'child-started').touch()\n"
			"deadline = time.monotonic() + 20\n"
			"while time.monotonic() < deadline:\n"
			" if select.select([int(sys.argv[2])], [], [], 0.01)[0]: break\n"
			" if (root / 'probe').exists(): (root / 'child-active').touch()\n"
			"(root / 'child-ended').touch()\n"
		)
		owner_code = (
			"from pathlib import Path\n"
			"import subprocess,sys,time\n"
			"sys.path.insert(0, sys.argv[1])\n"
			"import egl_trial_guard as g\n"
			"root = Path(sys.argv[3])\n"
			"with g.locked_guard(sys.argv[2]) as lock:\n"
			" lock.require_ready()\n"
			" lock.arm()\n"
			" subprocess.Popen([sys.executable, '-c', sys.argv[4], str(root), sys.argv[5]], "
			"stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, "
			"pass_fds=(int(sys.argv[5]),))\n"
			" deadline = time.monotonic() + 5\n"
			" while not (root / 'child-started').exists() and time.monotonic() < deadline: time.sleep(0.01)\n"
			" assert (root / 'child-started').exists()\n"
			" print('started', flush=True)\n"
			" time.sleep(20)\n"
		)
		restart_code = (
			"from pathlib import Path\n"
			"import sys\n"
			"sys.path.insert(0, sys.argv[1])\n"
			"import egl_trial_guard as g\n"
			"try:\n"
			" with g.locked_guard(sys.argv[2]) as lock:\n"
			"  lock.require_ready()\n"
			"  Path(sys.argv[3]).touch()\n"
			"except RuntimeError as error:\n"
			" print(error, file=sys.stderr)\n"
			" sys.exit(23)\n"
		)
		framebuffer = root / "framebuffer-started"
		command = [sys.executable, "-c", restart_code, str(TOOLS), str(self.path), str(framebuffer)]
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertTrue(framebuffer.exists())
		framebuffer.unlink()
		stop_read, stop_write = os.pipe()
		process = None
		try:
			process = subprocess.Popen(
				[sys.executable, "-c", owner_code, str(TOOLS), str(self.path), str(root), child_code, str(stop_read)],
				stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, pass_fds=(stop_read,),
			)
			os.close(stop_read)
			stop_read = -1
			readable, _, _ = select.select([process.stdout], [], [], 7)
			self.assertTrue(readable, "simulated trial did not start")
			self.assertEqual(process.stdout.readline().strip(), "started")
			process.kill()
			_, stderr = process.communicate(timeout=5)
			self.assertNotEqual(process.returncode, 0, stderr)
			(root / "probe").touch()
			deadline = time.monotonic() + 5
			while not (root / "child-active").exists():
				self.assertLess(time.monotonic(), deadline, "orphaned child did not respond")
				time.sleep(0.01)
			for _ in range(2):
				result = subprocess.run(command, capture_output=True, text=True, timeout=5)
				self.assertEqual(result.returncode, 23, result.stderr)
				self.assertIn("guard is armed", result.stderr)
				self.assertFalse(framebuffer.exists())
			os.close(stop_write)
			stop_write = -1
			deadline = time.monotonic() + 5
			while not (root / "child-ended").exists():
				self.assertLess(time.monotonic(), deadline, "simulated child did not stop")
				time.sleep(0.01)
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 23, result.stderr)
			self.assertFalse(framebuffer.exists())
		finally:
			if stop_read >= 0:
				os.close(stop_read)
			if stop_write >= 0:
				os.close(stop_write)
			if process is not None and process.poll() is None:
				process.kill()
				process.wait()
			if (root / "child-started").exists():
				deadline = time.monotonic() + 5
				while not (root / "child-ended").exists() and time.monotonic() < deadline:
					time.sleep(0.01)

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

	def test_competing_launchers_only_start_graphics_once(self):
		code = (
			"from pathlib import Path\n"
			"import os,sys\n"
			"sys.path.insert(0, sys.argv[1])\n"
			"import egl_trial_guard as g\n"
			"print('ready', flush=True)\n"
			"assert os.read(int(sys.argv[4]), 1) == b'x'\n"
			"try:\n"
			" with g.locked_guard(sys.argv[2]) as lock:\n"
			"  lock.require_ready()\n"
			"  lock.arm()\n"
			"  Path(sys.argv[3]).touch()\n"
			"  print('started', flush=True)\n"
			"  os.read(int(sys.argv[5]), 1)\n"
			"except BlockingIOError:\n"
			" print('busy', flush=True)\n"
			" sys.exit(23)\n"
		)
		gate_read, gate_write = os.pipe()
		release_read, release_write = os.pipe()
		processes = []
		try:
			for index in range(2):
				marker = Path(self.temp.name) / ("graphics-" + str(index))
				processes.append(subprocess.Popen(
					[sys.executable, "-c", code, str(TOOLS), str(self.path), str(marker), str(gate_read), str(release_read)],
					stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, pass_fds=(gate_read, release_read),
				))
			os.close(gate_read)
			gate_read = -1
			os.close(release_read)
			release_read = -1
			for process in processes:
				readable, _, _ = select.select([process.stdout], [], [], 5)
				self.assertTrue(readable, "launcher did not reach the start gate")
				self.assertEqual(process.stdout.readline().strip(), "ready")
			os.write(gate_write, b"xx")
			os.close(gate_write)
			gate_write = -1
			outcomes = []
			for process in processes:
				readable, _, _ = select.select([process.stdout], [], [], 5)
				self.assertTrue(readable, "launcher did not report its outcome")
				outcomes.append(process.stdout.readline().strip())
			self.assertCountEqual(outcomes, ["started", "busy"])
			self.assertEqual(len(list(Path(self.temp.name).glob("graphics-*"))), 1)
			self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")
			with self.assertRaises(BlockingIOError):
				with guard.locked_guard(self.path):
					pass
			os.close(release_write)
			release_write = -1
			for process, outcome in zip(processes, outcomes):
				_, stderr = process.communicate(timeout=5)
				self.assertEqual(process.returncode, 0 if outcome == "started" else 23, stderr)
			with guard.locked_guard(self.path) as lock:
				with self.assertRaisesRegex(RuntimeError, "guard is armed"):
					lock.require_ready()
		finally:
			for fd in (gate_read, gate_write, release_read, release_write):
				if fd >= 0:
					os.close(fd)
			for process in processes:
				if process.poll() is None:
					process.kill()
				process.communicate(timeout=5)

	def test_guarded_launch_holds_lock_and_keeps_guard_armed(self):
		started = Path(self.temp.name) / "started"
		stop = Path(self.temp.name) / "stop"
		code = (
			"from pathlib import Path\n"
			"import sys,time\n"
			"assert Path(sys.argv[1]).read_bytes() == b'ARMED\\n'\n"
			"Path(sys.argv[2]).touch()\n"
			"deadline = time.monotonic() + 20\n"
			"while not Path(sys.argv[3]).exists() and time.monotonic() < deadline: time.sleep(0.01)\n"
			"assert Path(sys.argv[3]).exists()\n"
			"sys.exit(7)\n"
		)
		command = [sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c", code,
			str(self.path / "state"), str(started), str(stop)]
		process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
		try:
			deadline = time.monotonic() + 5
			while not started.exists():
				self.assertIsNone(process.poll(), "guarded command exited before starting")
				self.assertLess(time.monotonic(), deadline, "guarded command did not start")
				time.sleep(0.01)
			with self.assertRaises(BlockingIOError):
				with guard.locked_guard(self.path):
					pass
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 125, result.stderr)
			stop.touch()
			_, stderr = process.communicate(timeout=5)
			self.assertEqual(process.returncode, 7, stderr)
			with guard.locked_guard(self.path) as lock:
				self.assertTrue(lock.is_armed())
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 125, result.stderr)
			self.assertIn("guard is armed", result.stderr)
		finally:
			stop.touch()
			if process.poll() is None:
				try:
					process.communicate(timeout=5)
				except subprocess.TimeoutExpired:
					process.kill()
					process.communicate(timeout=5)

	def test_guarded_launch_fails_closed_on_invalid_guard_or_missing_command(self):
		marker = Path(self.temp.name) / "started"
		code = "from pathlib import Path; import sys; Path(sys.argv[1]).touch()"
		command = [sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c", code, str(marker)]
		result = subprocess.run([sys.executable, str(WRAPPER), str(self.path)], capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 2, result.stderr)
		with guard.locked_guard(self.path) as lock:
			self.assertFalse(lock.is_armed())
		(self.path / "state").write_text("invalid\n", encoding="ascii")
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("guard state is invalid", result.stderr)
		self.assertFalse(marker.exists())
		(self.path / "state").unlink()
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Cannot start or wait:", result.stderr)
		self.assertFalse(marker.exists())
		path = Path(self.temp.name) / "missing-command-guard"
		guard.provision(path)
		result = subprocess.run(
			[sys.executable, str(WRAPPER), str(path), "--", str(Path(self.temp.name) / "not-a-command")],
			capture_output=True, text=True, timeout=5,
		)
		self.assertEqual(result.returncode, 125, result.stderr)
		self.assertIn("Cannot start or wait:", result.stderr)
		with guard.locked_guard(path) as lock:
			self.assertTrue(lock.is_armed())

	def test_guarded_launch_reports_child_signal(self):
		result = subprocess.run(
			[sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c",
			 "import os,signal; os.kill(os.getpid(), signal.SIGTERM)"],
			capture_output=True, text=True, timeout=5,
		)
		self.assertEqual(result.returncode, 143, result.stderr)
		with guard.locked_guard(self.path) as lock:
			self.assertTrue(lock.is_armed())

	def test_guarded_launch_owner_death_leaves_orphan_and_blocks_restart(self):
		root = Path(self.temp.name)
		code = (
			"from pathlib import Path\n"
			"import sys,time\n"
			"root = Path(sys.argv[1])\n"
			"(root / 'child-started').touch()\n"
			"deadline = time.monotonic() + 20\n"
			"while root.exists() and not (root / 'stop-child').exists() and time.monotonic() < deadline:\n"
			" if (root / 'probe-child').exists(): (root / 'child-active').touch()\n"
			" time.sleep(0.01)\n"
			"if root.exists(): (root / 'child-ended').touch()\n"
		)
		command = [sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c", code, str(root)]
		process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
		try:
			deadline = time.monotonic() + 5
			while not (root / "child-started").exists():
				self.assertIsNone(process.poll(), "guarded child exited before starting")
				self.assertLess(time.monotonic(), deadline, "guarded child did not start")
				time.sleep(0.01)
			process.kill()
			self.assertNotEqual(process.wait(timeout=5), 0)
			(root / "probe-child").touch()
			deadline = time.monotonic() + 5
			while not (root / "child-active").exists():
				self.assertLess(time.monotonic(), deadline, "orphan did not respond")
				time.sleep(0.01)
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 125, result.stderr)
			self.assertIn("guard is armed", result.stderr)
			(root / "stop-child").touch()
			deadline = time.monotonic() + 5
			while not (root / "child-ended").exists():
				self.assertLess(time.monotonic(), deadline, "orphan did not stop")
				time.sleep(0.01)
		finally:
			(root / "stop-child").touch()
			if process.poll() is None:
				process.kill()
				process.wait()
			if (root / "child-started").exists():
				deadline = time.monotonic() + 5
				while not (root / "child-ended").exists() and time.monotonic() < deadline:
					time.sleep(0.01)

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

	def test_reprovisioned_directory_bypasses_original_guard_lock(self):
		root = Path(self.temp.name)
		original = root / "original-guard"
		started = root / "simulated-start"
		command = [
			sys.executable, str(WRAPPER), str(self.path), "--", sys.executable, "-c",
			"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(started),
		]

		with guard.locked_guard(self.path) as lock:
			lock.arm()
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 125, result.stderr)
			self.assertFalse(started.exists())

			self.path.rename(original)
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 125, result.stderr)
			self.assertFalse(started.exists())

			guard.provision(self.path)
			self.assertTrue(lock.is_armed())
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 0, result.stderr)
			self.assertTrue(started.exists())
			self.assertTrue(lock.is_armed())
			self.assertEqual((original / "state").read_bytes(), b"ARMED\n")
			self.assertEqual((self.path / "state").read_bytes(), b"ARMED\n")

	def test_simulated_independent_anchor_requires_preserved_identity(self):
		for replace_anchor in (False, True):
			with self.subTest(replace_anchor=replace_anchor):
				root = Path(self.temp.name) / ("anchor-" + str(replace_anchor))
				root.mkdir()
				anchor = root / "authority"
				primary = root / "guard"
				started = root / "simulated-start"
				guard.provision(anchor)
				guard.provision(primary)
				command = [
					sys.executable, str(WRAPPER), str(anchor), "--",
					sys.executable, str(WRAPPER), str(primary), "--",
					sys.executable, "-c",
					"from pathlib import Path; import sys; Path(sys.argv[1]).touch()", str(started),
				]
				with guard.locked_guard(anchor) as authority, guard.locked_guard(primary) as original:
					authority.arm()
					original.arm()
					primary.rename(root / "old-guard")
					guard.provision(primary)
					result = subprocess.run(command, capture_output=True, text=True, timeout=5)
					self.assertEqual(result.returncode, 125, result.stderr)
					self.assertFalse(started.exists())
					self.assertTrue(authority.is_armed())
					self.assertTrue(original.is_armed())

					if replace_anchor:
						anchor.rename(root / "old-authority")
						guard.provision(anchor)
						result = subprocess.run(command, capture_output=True, text=True, timeout=5)
						self.assertEqual(result.returncode, 0, result.stderr)
						self.assertTrue(started.exists())

				if not replace_anchor:
					result = subprocess.run(command, capture_output=True, text=True, timeout=5)
					self.assertEqual(result.returncode, 125, result.stderr)
					self.assertIn("guard is armed", result.stderr)
					self.assertFalse(started.exists())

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

	def test_diagnostic_reports_ready_armed_and_busy_without_changing_state(self):
		command = [sys.executable, str(TOOLS / "egl_trial_guard.py"), str(self.path)]
		state = self.path / "state"
		before = state.read_bytes()
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 0, result.stderr)
		self.assertIn("State: READY", result.stdout)
		self.assertIn("graphics safety and display release are not established", result.stdout)
		self.assertEqual(state.read_bytes(), before)
		with guard.locked_guard(self.path) as lock:
			result = subprocess.run(command, capture_output=True, text=True, timeout=5)
			self.assertEqual(result.returncode, 2, result.stderr)
			self.assertIn("Guard is busy; state is unknown", result.stderr)
			self.assertEqual(state.read_bytes(), before)
			lock.arm()
		before = state.read_bytes()
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 1, result.stderr)
		self.assertIn("State: ARMED", result.stdout)
		self.assertIn("graphics safety and display release are not established", result.stdout)
		self.assertEqual(state.read_bytes(), before)

	def test_diagnostic_rejects_missing_or_corrupt_state(self):
		command = [sys.executable, str(TOOLS / "egl_trial_guard.py"), str(self.path)]
		state = self.path / "state"
		state.write_text("invalid\n", encoding="ascii")
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 2, result.stderr)
		self.assertIn("Cannot inspect guard: guard state is invalid", result.stderr)
		self.assertEqual(state.read_text(), "invalid\n")
		state.unlink()
		result = subprocess.run(command, capture_output=True, text=True, timeout=5)
		self.assertEqual(result.returncode, 2, result.stderr)
		self.assertIn("Cannot inspect guard:", result.stderr)
		self.assertFalse(state.exists())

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
