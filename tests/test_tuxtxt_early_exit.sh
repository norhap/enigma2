#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
libdir="$root/.egl-test-deps/prefix/lib"
library="$libdir/libtuxtxt32bpp.so.0"

if ! command -v bwrap >/dev/null 2>&1; then
	echo "Bubblewrap is required; refusing to run without isolation" >&2
	exit 1
fi
if [ ! -f "$library" ]; then
	echo "TuxTxt test library not found: $library" >&2
	exit 1
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/enigma-tuxtxt.XXXXXXXX")
cleanup()
{
	rm -f -- "$tmp/framebuffer" "$tmp/test"
	rmdir -- "$tmp"
}
trap cleanup EXIT

: > "$tmp/framebuffer"
cc -std=c11 -O2 -Wall -Wextra -Werror \
	"$root/tests/test_tuxtxt_early_exit.c" "$library" \
	-Wl,-rpath-link,"$libdir" -o "$tmp/test"

bwrap --unshare-all --die-with-parent --new-session \
	--ro-bind / / --dev /dev --proc /proc --dir /dev/fb \
	--bind "$tmp/framebuffer" /dev/fb0 \
	--bind "$tmp/framebuffer" /dev/fb/0 \
	--clearenv --setenv LD_LIBRARY_PATH "$libdir" --setenv LC_ALL C \
	-- "$tmp/test" "$tmp/framebuffer"
