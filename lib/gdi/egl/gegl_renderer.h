#pragma once

#include <EGL/egl.h>
#include <lib/gdi/egl/gtexture_cache.h>
#include <lib/gdi/egl/shader/gtexture_shader.h>
#include <thread>

// Experimental off-screen drawing only; this does not own the EGL context,
// framebuffer or window. All operations run on the initializing thread.
// The caller controls viewport, blending and clipping, and keeps surface data
// and palette stable during each draw.
class gEGLRenderer
{
	gTextureCache m_cache;
	gTextureShader m_shader;
	EGLContext m_context = EGL_NO_CONTEXT;
	std::thread::id m_owner;

	bool onOwnerThread(const char *operation) const;
	bool currentContext(const char *operation) const;

public:
	gEGLRenderer() = default;
	~gEGLRenderer();
	gEGLRenderer(const gEGLRenderer &) = delete;
	gEGLRenderer &operator=(const gEGLRenderer &) = delete;

	// Requires an existing current GLES2 context and gles::version == 2.
	bool init(int width, int height);
	bool drawSurface(const gUnmanagedSurface &surface, float x, float y, float width, float height);
	// Release before the context is destroyed. contextLost is only for a
	// genuinely lost or destroyed context; it performs no GL calls.
	bool release();
	bool contextLost();
};
