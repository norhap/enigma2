#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
src="$root/.egl-test-deps/tuxtxt-oe-src"
libdir="$root/.egl-test-deps/tuxtxt-oe-prefix/lib"
library="$libdir/libtuxtxt.so"

if ! command -v bwrap >/dev/null 2>&1; then
	echo "Bubblewrap is required; refusing to run without isolation" >&2
	exit 1
fi
if [ ! -f "$library" ] || [ ! -f "$src/libtuxtxt/config.h" ]; then
	echo "The private OE Alliance TuxTxt build is missing" >&2
	exit 1
fi
if [ "$(git -C "$src" rev-parse HEAD)" != 6279329f8920ee961cb445b90fd406ad7ffc27bd ] ||
	[ "$(git -C "$src" hash-object libtuxtxt/tuxtxt_common.h)" != 227779dfc8576b0d1196371a4b8b70522766044a ] ||
	[ "$(git -C "$src" hash-object tuxtxt/tuxtxt.c)" != e9f2ccef2fd5932137db25555b90b0060db5fe9c ]; then
	echo "Unexpected TuxTxt source revision or content" >&2
	exit 1
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/enigma-tuxtxt-render.XXXXXXXX")
cleanup()
{
	rm -f -- "$tmp/framebuffer" "$tmp/test"
	rmdir -- "$tmp"
}
trap cleanup EXIT

: > "$tmp/framebuffer"
cc -std=c11 -O2 -Wall -Wextra -Werror \
	-I"$src/libtuxtxt" $(pkg-config --cflags freetype2) \
	"$root/tests/test_tuxtxt_render_cleanup.c" "$library" \
	-Wl,--export-dynamic -o "$tmp/test"

sha256sum "$library"
bwrap --unshare-all --die-with-parent --new-session \
	--ro-bind / / --dev /dev --proc /proc --dir /dev/fb \
	--bind "$tmp/framebuffer" /dev/fb0 \
	--bind "$tmp/framebuffer" /dev/fb/0 \
	--clearenv --setenv LD_LIBRARY_PATH "$libdir" --setenv LC_ALL C \
	-- "$tmp/test" "$tmp/framebuffer"
