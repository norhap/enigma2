#pragma once

#include <EGL/egl.h>
#include <lib/gdi/egl/gtexture_cache.h>
#include <lib/gdi/egl/shader/gtexture_shader.h>
#include <lib/gdi/egl/shader/gtext_shader.h>
#include <lib/gdi/egl/shader/gglyph_lut_shader.h>
#include <lib/gdi/egl/shader/gadvanced_shader.h>
#include <lib/gdi/erect.h>
#include <lib/gdi/gfont_atlas.h>
#include <thread>

class gRegion;

enum class gEGLBlendMode { none, exact, standard };

// Experimental off-screen drawing only; this does not own the EGL context,
// framebuffer or window. All operations run on the initializing thread.
// The caller controls viewport, blending and clipping, and keeps surface data
// and palette stable during each draw.
class gEGLRenderer
{
	gTextureCache m_cache;
	gTextureShader m_shader;
	gTextShader m_textShader;
	// CPU-side glyph masks; uploaded to m_glyphTexture by syncGlyphAtlas.
	gFontAtlas m_glyphAtlas;
	ePtr<gPixmap> m_uploadedAtlas;
	GLuint m_glyphTexture = 0;
	bool m_textReady = false;
	gGlyphLutShader m_glyphLut;
	bool m_glyphLutReady = false;
	gAdvancedShader m_advancedShader;
	bool m_advancedReady = false;
	EGLContext m_context = EGL_NO_CONTEXT;
	std::thread::id m_owner;
	GLuint m_sceneTexture = 0;
	GLuint m_sceneFramebuffer = 0;
	// Framebuffer bound on the context, read once in init. Only this renderer binds framebuffers.
	GLuint m_boundFramebuffer = 0;
	int m_sceneWidth = 0;
	int m_sceneHeight = 0;
	int m_outputWidth = 0;
	int m_outputHeight = 0;
	bool m_sceneValid = false;
	GLuint m_previousFrame = 0;
	GLuint m_nextFrame = 0;

	bool onOwnerThread(const char *operation) const;
	bool currentContext(const char *operation) const;
	void bindFramebuffer(GLuint framebuffer);
	// Scene operations leave the scene framebuffer bound; screen draws must call this first.
	void bindScreen();
	// Copies the current scene into a new texture; texture is 0 on failure.
	bool copySceneTexture(GLuint &texture);
	// Copies a rectangle of the scene in the same orientation as copySceneTexture.
	bool copySceneRegion(int x, int y, int width, int height, GLuint &texture);
	// Copies the current scene as a frame of a transition; texture is 0 on failure.
	bool copySceneFrame(GLuint &texture);

public:
	gEGLRenderer() = default;
	~gEGLRenderer();
	gEGLRenderer(const gEGLRenderer &) = delete;
	gEGLRenderer &operator=(const gEGLRenderer &) = delete;

	// Requires an existing current GLES2 context and gles::version == 2.
	bool init(int width, int height);
	bool drawSurface(const gUnmanagedSurface &surface, float x, float y, float width, float height);
	// A retained GPU scene uses the CPU surface's top row as texture row zero.
	// Fill is an overwrite, with the same inverted alpha convention as gPixmap.
	// Readback writes only pixel bytes, leaving row padding unchanged.
	bool createScene(const gUnmanagedSurface &surface);
	// With fullOverwrite, the next operation must overwrite every scene pixel
	// before any readback or presentation.
	bool resetScene(const gUnmanagedSurface &surface, bool fullOverwrite = false);
	bool fillScene(const gRegion &clip, const gRGB &color);
	// Copy an unscaled 32-bit or indexed 8-bit surface.
	// Alpha test follows the software threshold for the source format.
	// The destination may extend outside the scene; clip rectangles must be in bounds.
	// No CPU copy of the destination is updated by this operation.
	bool supportsExactBlend();
	bool blitScene(const gUnmanagedSurface &source, int x, int y, const gRegion &clip,
		bool alphaTest = false, gEGLBlendMode blend = gEGLBlendMode::none);
	// Draw an 8bpp glyph mask into the scene with the 16-level coverage LUT (uint32 ARGB
	// entries, as written by eTextPara::blit). Needs the scene; the CPU surface is not touched.
	bool drawGlyph(const gUnmanagedSurface &glyph, int x, int y, const uint32_t *lut, const gRegion &clip);
	// Copy only the indicated regions between the CPU surface and GPU scene.
	bool updateScene(const gUnmanagedSurface &surface, const gRegion &clip);
	bool readScene(gUnmanagedSurface &surface, const gRegion &clip);
	bool readScene(gUnmanagedSurface &surface);
	bool drawScene(float x, float y, float width, float height);
	// Draw the source rectangle of a retained copy (see captureSceneCopy) onto the screen.
	// Texture coordinates follow the scene convention: row zero is the top row.
	// The caller controls blending and clipping.
	bool drawRetainedRect(GLuint texture, int textureWidth, int textureHeight, const eRect &dest,
		const eRect &source, float alpha);
	bool drawClippedRetainedRect(GLuint texture, int textureWidth, int textureHeight, const eRect &area,
		const gRoundedClip &clip);
	// Uploads a pixmap for drawPixmapTexture and drawRetainedContent. Release it with releaseSceneCopy.
	GLuint uploadPixmapTexture(const gUnmanagedSurface &surface);
	// Draws the area of a retained copy without the row background behind its content.
	bool drawRetainedContent(GLuint texture, int textureWidth, int textureHeight, const eRect &area,
		const gRowBackground &background);
	// Draws an unscaled pixmap texture at dest, cut to clip. Alpha test modes replace the
	// pixels; alphaTestOff leaves blending to the caller. A radius also cuts it to the
	// rounded outline of clip.
	bool drawPixmapTexture(GLuint texture, const eRect &dest, const eRect &clip, int alphaTest,
		float radius = 0.0f, uint8_t edges = 0);
	// Fill a rounded rectangle using the gPixmap alpha convention. Two- and three-colour
	// gradients follow software pixel positions; more colours are evenly spaced.
	bool drawRoundedRect(const eRect &dest, float radius, const gRGB *colors, int count, bool vertical,
		uint8_t edges = 15);
	bool destroyScene();
	// Upload the start and end of a transition once each. Both must be 32-bit
	// but may differ in size; each one fills the destination rectangle.
	bool captureFrame(const gUnmanagedSurface &surface);
	// Copy the retained GPU scene as the start of a transition, without a CPU upload.
	// Requires a scene of the same size as the surface.
	bool captureSceneFrame(const gUnmanagedSurface &surface);
	// Copy the retained scene into a texture owned by the caller; texture is 0 on failure.
	// Release it with releaseSceneCopy before the context is destroyed.
	bool captureSceneCopy(GLuint &texture);
	// Copy only a rectangle of the retained scene, with the same row order as captureSceneCopy.
	// The texture is rect.width() by rect.height(); texture is 0 on failure.
	bool captureSceneRect(const eRect &rect, GLuint &texture);
	void releaseSceneCopy(GLuint &texture);
	// Upload queued glyph masks to the GPU atlas. Dirty rectangles only; a new
	// atlas pixmap is uploaded in full. Does not draw anything.
	bool syncGlyphAtlas();
	bool prepareTransition(const gUnmanagedSurface &surface);
	// The same, with a copy of the retained scene as the end of the transition.
	bool prepareSceneTransition();
	// Mix both frames into straight alpha; the caller must disable blending.
	// A progress of 1 draws only the new frame, exactly like drawSurface.
	bool drawTransition(float x, float y, float width, float height, float progress);
	bool hasFrames() const { return m_previousFrame || m_nextFrame; }
	bool discardFrames();
	// Release before the context is destroyed. contextLost is only for a
	// genuinely lost or destroyed context; it performs no GL calls.
	bool release();
	bool contextLost();
};
