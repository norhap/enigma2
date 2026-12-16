#!/usr/bin/env python3

import argparse
import subprocess
import sys

from egl_trial_guard import locked_guard


def main():
	parser = argparse.ArgumentParser(description="Experimental guard wrapper for simulated commands only")
	parser.add_argument("guard", help="explicitly provisioned guard directory")
	parser.add_argument("command", nargs=argparse.REMAINDER, help="simulated command and arguments")
	args = parser.parse_args()
	if not args.command:
		parser.error("a simulated command is required")
	try:
		with locked_guard(args.guard) as guard:
			guard.arm()
			result = subprocess.run(args.command, check=False)
	except (OSError, ValueError, RuntimeError) as error:
		print("[EGL guard wrapper] Cannot start or wait: %s" % error, file=sys.stderr)
		return 125
	if result.returncode < 0:
		return 128 - result.returncode
	return result.returncode


if __name__ == "__main__":
	sys.exit(main())
