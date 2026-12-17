#!/usr/bin/env python3

import argparse
from pathlib import Path
import subprocess
import sys


def main():
	parser = argparse.ArgumentParser(description="Experimental startup for simulated commands only")
	parser.add_argument("guard", help="explicitly provisioned guard directory")
	parser.add_argument("command", nargs=argparse.REMAINDER, help="simulated command and arguments")
	args = parser.parse_args()
	if not args.command:
		parser.error("a simulated command is required")
	tools = Path(__file__).resolve().parent
	try:
		policy = subprocess.run(
			[sys.executable, str(tools / "egl_trial_boot_policy.py"), args.guard],
			capture_output=True, text=True, check=False,
		)
		if policy.stderr:
			sys.stderr.write(policy.stderr)
		if policy.returncode != 0:
			print("[EGL experimental startup] Boot policy failed with status %s" % policy.returncode, file=sys.stderr)
			return 125
		if policy.stdout != "OMIT_BOOTLOGO\n":
			print("[EGL experimental startup] Invalid boot policy decision", file=sys.stderr)
			return 125
		result = subprocess.run(
			[sys.executable, str(tools / "egl_trial_guarded_launch.py"), args.guard, "--"] + args.command,
			check=False,
		)
	except OSError as error:
		print("[EGL experimental startup] Cannot start or wait: %s" % error, file=sys.stderr)
		return 125
	if result.returncode < 0:
		return 128 - result.returncode
	return result.returncode


if __name__ == "__main__":
	sys.exit(main())
