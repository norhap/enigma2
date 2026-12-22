#undef ENABLE_GLES_SHADERS

#include <lib/gdi/grc.h>
#include <lib/gdi/fb.h>

#include <cstddef>

std::size_t externalOpcodeSize() { return sizeof(gOpcode); }
std::size_t externalOpcodePayloadOffset() { return offsetof(gOpcode, parm); }
std::size_t externalPainterSize() { return sizeof(gPainter); }
std::size_t externalDCSize() { return sizeof(gDC); }
std::size_t externalFramebufferSize() { return sizeof(fbClass); }
