// The 0d4de00 baseline values are part of the opcode ABI with Vu+ GLES2.
#ifndef USE_LIBVUGLES2
#define USE_LIBVUGLES2
#endif

#include <lib/gdi/grc.h>

static_assert(gOpcode::sendHide == 33, "sendHide opcode changed");
static_assert(gOpcode::invoke == 34, "invoke opcode changed");
static_assert(gOpcode::sendShowItem == 35, "sendShowItem opcode changed");
static_assert(gOpcode::setFlush == 36, "setFlush opcode changed");
static_assert(gOpcode::setView == 37, "setView opcode changed");
