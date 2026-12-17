#!/usr/bin/env python3

import argparse
import sys

from egl_trial_guard import locked_guard


def main():
	parser = argparse.ArgumentParser(description="Experimental bootlogo suppression policy for simulation only")
	parser.add_argument("guard", help="explicitly provisioned guard directory")
	args = parser.parse_args()
	try:
		with locked_guard(args.guard) as guard:
			guard.is_armed()
	except BlockingIOError:
		print("[EGL boot policy] Guard is busy; cannot determine state", file=sys.stderr)
		return 125
	except (OSError, ValueError) as error:
		print("[EGL boot policy] Cannot inspect guard: %s" % error, file=sys.stderr)
		return 125
	print("OMIT_BOOTLOGO")
	return 0


if __name__ == "__main__":
	sys.exit(main())
