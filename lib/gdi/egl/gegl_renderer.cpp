#include <lib/gdi/egl/gegl_renderer.h>
#include <lib/gdi/egl/gscene_readback.h>
#include <lib/gdi/egl/gegl_traffic_stats.h>
#include <lib/base/eerror.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/region.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <limits>
#include <memory>
#include <new>

namespace
{
bool validSceneSurface(const gUnmanagedSurface &surface)
{
	if (!surface.data || surface.bpp != 32 || surface.bypp != 4 ||
		surface.x <= 0 || surface.y <= 0 || surface.stride <= 0 ||
		surface.x > surface.stride / 4)
		return false;
	const size_t width = static_cast<size_t>(surface.x);
	const size_t height = static_cast<size_t>(surface.y);
	const size_t stride = static_cast<size_t>(surface.stride);
	const size_t limit = static_cast<size_t>(std::numeric_limits<std::ptrdiff_t>::max());
	return height <= limit / width / 4 &&
		(height - 1) <= (limit - width * 4) / stride;
}

bool validSceneBlitSource(const gUnmanagedSurface &surface)
{
	if (surface.bpp != 8)
		return validSceneSurface(surface);
	if (!surface.data || surface.bypp != 1 || surface.x <= 0 || surface.y <= 0 ||
		surface.stride < surface.x ||
		(surface.clut.data && (surface.clut.colors < 0 || surface.clut.colors > 256)))
		return false;
	const size_t width = static_cast<size_t>(surface.x);
	const size_t height = static_cast<size_t>(surface.y);
	const size_t limit = static_cast<size_t>(std::numeric_limits<std::ptrdiff_t>::max());
	return height <= limit / width / 4 &&
		(height - 1) <= (limit - width) / static_cast<size_t>(surface.stride);
}

bool sceneRegionBytes(const gRegion &clip, int width, int height, size_t &bytes)
{
	bytes = 0;
	const size_t limit = static_cast<size_t>(std::numeric_limits<std::ptrdiff_t>::max());
	for (const eRect &rect : clip.rects) {
		if (rect.empty())
			continue;
		if (rect.left() < 0 || rect.top() < 0 || rect.right() > width || rect.bottom() > height)
			return false;
		const size_t row = static_cast<size_t>(rect.width()) * 4;
		const size_t rows = static_cast<size_t>(rect.height());
		if (row > (limit - bytes) / rows)
			return false;
		bytes += row * rows;
	}
	return true;
}
}

gEGLRenderer::~gEGLRenderer()
{
	if (m_context != EGL_NO_CONTEXT)
		eWarning("[gEGLRenderer] destroyed without releasing or reporting context loss");
}

bool gEGLRenderer::onOwnerThread(const char *operation) const
{
	if (m_owner != std::this_thread::get_id()) {
		eWarning("[gEGLRenderer] %s called outside the owning thread", operation);
		return false;
	}
	return true;
}

bool gEGLRenderer::currentContext(const char *operation) const
{
	if (m_context == EGL_NO_CONTEXT) {
		eWarning("[gEGLRenderer] %s called without an initialized renderer", operation);
		return false;
	}
	if (!onOwnerThread(operation))
		return false;
	if (eglGetCurrentContext() != m_context) {
		eWarning("[gEGLRenderer] %s called without the owning EGL context current", operation);
		return false;
	}
	return true;
}

bool gEGLRenderer::init(int width, int height)
{
	if (m_context != EGL_NO_CONTEXT || width <= 0 || height <= 0) {
		eWarning("[gEGLRenderer] already initialized or invalid resolution %dx%d", width, height);
		return false;
	}
	const EGLContext context = eglGetCurrentContext();
	const EGLDisplay display = eglGetCurrentDisplay();
	EGLint version = 0;
	if (context == EGL_NO_CONTEXT || display == EGL_NO_DISPLAY ||
		eglQueryContext(display, context, EGL_CONTEXT_CLIENT_VERSION, &version) != EGL_TRUE ||
		version != 2 || gles::version != 2) {
		eWarning("[gEGLRenderer] a current GLES2 context and matching version are required");
		return false;
	}
	if (!m_shader.init())
		return false;
	// Glyph rendering is optional: without it, text keeps using the CPU path.
	m_textReady = m_textShader.init() && m_glyphAtlas.init();
	m_glyphLutReady = m_textReady && m_glyphLut.init();
	if (!m_textReady)
		eWarning("[gEGLRenderer] GPU glyph path unavailable, text stays on the CPU");
	m_advancedReady = m_advancedShader.init();
	if (!m_advancedReady)
		eWarning("[gEGLRenderer] rounded rectangle shader unavailable");
	m_shader.setResolution(width, height);
	if (m_textReady)
		m_textShader.setResolution(width, height);
	if (m_advancedReady)
		m_advancedShader.setResolution(width, height);
	GLint framebuffer = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
	m_boundFramebuffer = static_cast<GLuint>(framebuffer);
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] failed to set projection: 0x%x", error);
		m_glyphLut.release();
		m_glyphLutReady = false;
		m_textShader.release();
		m_glyphAtlas.release();
		m_textReady = false;
		m_advancedShader.release();
		m_advancedReady = false;
		m_shader.release();
		return false;
	}
	m_context = context;
	m_owner = std::this_thread::get_id();
	m_outputWidth = width;
	m_outputHeight = height;
	return true;
}

bool gEGLRenderer::drawSurface(const gUnmanagedSurface &surface, float x, float y, float width, float height)
{
	if (!currentContext("draw"))
		return false;
	if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
		width <= 0 || height <= 0) {
		eWarning("[gEGLRenderer] invalid destination rectangle");
		return false;
	}
	const bool cached = gTextureCache::canCache(surface);
	const GLuint texture = cached ? m_cache.getTexture(surface) : uploadSurfaceTexture(surface);
	if (!texture)
		return false;
	const bool luma = surface.bpp == 8 && !surface.clut.data;
	bindScreen();
	const bool drawn = m_shader.drawTexture(x, y, width, height, texture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, luma);
	if (!cached) {
		glDeleteTextures(1, &texture);
		const GLenum error = glGetError();
		if (error != GL_NO_ERROR) {
			eWarning("[gEGLRenderer] failed to delete temporary texture: 0x%x", error);
			return false;
		}
	}
	return drawn;
}

void gEGLRenderer::bindFramebuffer(GLuint framebuffer)
{
	if (m_boundFramebuffer == framebuffer)
		return;
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	m_boundFramebuffer = framebuffer;
}

void gEGLRenderer::bindScreen()
{
	bindFramebuffer(0);
	glViewport(0, 0, m_outputWidth, m_outputHeight);
}

bool gEGLRenderer::createScene(const gUnmanagedSurface &surface)
{
	if (!currentContext("createScene") || m_sceneFramebuffer || !validSceneSurface(surface)) {
		eWarning("[gEGLRenderer] cannot create scene from this surface");
		return false;
	}
	const GLuint previousFramebuffer = m_boundFramebuffer;
	const GLuint texture = uploadSurfaceTexture(surface);
	if (!texture)
		return false;
	GLuint framebuffer = 0;
	glGenFramebuffers(1, &framebuffer);
	if (framebuffer) {
		bindFramebuffer(framebuffer);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	}
	const GLenum status = framebuffer ? glCheckFramebufferStatus(GL_FRAMEBUFFER) : 0;
	GLint red = 0, green = 0, blue = 0, alpha = 0;
	if (status == GL_FRAMEBUFFER_COMPLETE) {
		glGetIntegerv(GL_RED_BITS, &red);
		glGetIntegerv(GL_GREEN_BITS, &green);
		glGetIntegerv(GL_BLUE_BITS, &blue);
		glGetIntegerv(GL_ALPHA_BITS, &alpha);
	}
	const GLenum error = glGetError();
	bindFramebuffer(previousFramebuffer);
	const GLenum restoreError = glGetError();
	if (!framebuffer || status != GL_FRAMEBUFFER_COMPLETE || error != GL_NO_ERROR ||
		restoreError != GL_NO_ERROR || red < 8 || green < 8 || blue < 8 || alpha < 8) {
		eWarning("[gEGLRenderer] scene framebuffer unavailable: status=0x%x error=0x%x restore=0x%x rgba=%d/%d/%d/%d",
			status, error, restoreError, red, green, blue, alpha);
		if (framebuffer)
			glDeleteFramebuffers(1, &framebuffer);
		glDeleteTextures(1, &texture);
		return false;
	}
	m_sceneFramebuffer = framebuffer;
	m_sceneTexture = texture;
	m_sceneWidth = surface.x;
	m_sceneHeight = surface.y;
	m_sceneValid = true;
	return true;
}

bool gEGLRenderer::resetScene(const gUnmanagedSurface &surface, bool fullOverwrite)
{
	if (!currentContext("resetScene"))
		return false;
	if (m_sceneValid && surface.x == m_sceneWidth && surface.y == m_sceneHeight) {
		if (fullOverwrite && validSceneSurface(surface))
			return true;
		if (updateScene(surface, gRegion(eRect(0, 0, m_sceneWidth, m_sceneHeight))))
			return true;
		if (!destroyScene())
			eWarning("[gEGLRenderer] failed to discard scene after reset failure");
		return false;
	}
	if (m_sceneFramebuffer && !destroyScene())
		return false;
	return createScene(surface);
}

bool gEGLRenderer::fillScene(const gRegion &clip, const gRGB &color)
{
	if (!currentContext("fillScene") || !m_sceneValid) {
		eWarning("[gEGLRenderer] no usable scene for fill");
		return false;
	}
	for (const eRect &rect : clip.rects) {
		if (!rect.empty() && (rect.left() < 0 || rect.top() < 0 ||
			rect.right() > m_sceneWidth || rect.bottom() > m_sceneHeight)) {
			eWarning("[gEGLRenderer] scene fill lies outside the surface");
			return false;
		}
	}
	GLint scissor[4] = {};
	GLfloat clearColor[4] = {};
	GLboolean colorMask[4] = {};
	glGetIntegerv(GL_SCISSOR_BOX, scissor);
	glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
	glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
	const bool scissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
	const bool ditherEnabled = glIsEnabled(GL_DITHER);
	if (glGetError() != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] cannot save GL state for scene fill");
		return false;
	}
	bindFramebuffer(m_sceneFramebuffer);
	glEnable(GL_SCISSOR_TEST);
	glDisable(GL_DITHER);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glClearColor(color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, (255 - color.a) / 255.0f);
	for (const eRect &rect : clip.rects) {
		if (!rect.empty()) {
			glScissor(rect.left(), rect.top(), rect.width(), rect.height());
			glClear(GL_COLOR_BUFFER_BIT);
		}
	}
	const GLenum error = glGetError();
	glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
	if (!scissorEnabled)
		glDisable(GL_SCISSOR_TEST);
	if (ditherEnabled)
		glEnable(GL_DITHER);
	glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
	glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
	const GLenum restoreError = glGetError();
	if (error != GL_NO_ERROR || restoreError != GL_NO_ERROR) {
		m_sceneValid = false;
		eWarning("[gEGLRenderer] scene fill failed: 0x%x, restore 0x%x", error, restoreError);
		return false;
	}
	return true;
}

bool gEGLRenderer::supportsExactBlend()
{
	return currentContext("supportsExactBlend") && m_shader.supportsExactBlend();
}

bool gEGLRenderer::blitScene(const gUnmanagedSurface &source, int x, int y, const gRegion &clip,
	bool alphaTest, gEGLBlendMode blend)
{
	if (!currentContext("blitScene") || !m_sceneValid || !validSceneBlitSource(source) ||
		(blend != gEGLBlendMode::none && alphaTest) ||
		(blend == gEGLBlendMode::exact && !m_shader.supportsExactBlend())) {
		eWarning("[gEGLRenderer] invalid scene blit");
		return false;
	}
	const bool alphaBlend = blend != gEGLBlendMode::none;
	const bool exactBlend = blend == gEGLBlendMode::exact;
	const bool standardBlend = blend == gEGLBlendMode::standard;
	size_t bytes = 0;
	if (!sceneRegionBytes(clip, m_sceneWidth, m_sceneHeight, bytes)) {
		eWarning("[gEGLRenderer] invalid scene blit region");
		return false;
	}
	if (!bytes || static_cast<int64_t>(x) + source.x <= 0 ||
		static_cast<int64_t>(y) + source.y <= 0 || x >= m_sceneWidth || y >= m_sceneHeight)
		return true;
	GLint scissor[4] = {};
	GLint activeTexture = 0, texture0 = 0, texture1 = 0;
	GLint blendSrcRgb = 0, blendDstRgb = 0, blendSrcAlpha = 0, blendDstAlpha = 0;
	GLint blendEquationRgb = 0, blendEquationAlpha = 0;
	GLboolean colorMask[4] = {};
	glGetIntegerv(GL_SCISSOR_BOX, scissor);
	glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
	const bool scissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
	const bool blendEnabled = glIsEnabled(GL_BLEND);
	const bool ditherEnabled = glIsEnabled(GL_DITHER);
	const bool depthEnabled = glIsEnabled(GL_DEPTH_TEST);
	const bool stencilEnabled = glIsEnabled(GL_STENCIL_TEST);
	const bool cullEnabled = glIsEnabled(GL_CULL_FACE);
	const bool sampleCoverageEnabled = glIsEnabled(GL_SAMPLE_COVERAGE);
	const bool alphaCoverageEnabled = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
	if (standardBlend) {
		glGetIntegerv(GL_BLEND_SRC_RGB, &blendSrcRgb);
		glGetIntegerv(GL_BLEND_DST_RGB, &blendDstRgb);
		glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendSrcAlpha);
		glGetIntegerv(GL_BLEND_DST_ALPHA, &blendDstAlpha);
		glGetIntegerv(GL_BLEND_EQUATION_RGB, &blendEquationRgb);
		glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &blendEquationAlpha);
	}
	if (alphaBlend) {
		glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
		glActiveTexture(GL_TEXTURE0);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture0);
		if (exactBlend) {
			glActiveTexture(GL_TEXTURE1);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture1);
			glActiveTexture(GL_TEXTURE0);
		}
	}
	if (glGetError() != GL_NO_ERROR) {
		if (alphaBlend)
			glActiveTexture(activeTexture);
		eWarning("[gEGLRenderer] cannot save GL state for scene blit");
		return false;
	}
	const bool cached = (standardBlend || blend == gEGLBlendMode::none) && gTextureCache::canCache32(source);
	const GLuint texture = cached ? m_cache.getTexture(source) : uploadSurfaceTexture(source);
	if (!texture) {
		if (alphaBlend)
			glActiveTexture(activeTexture);
		return false;
	}
	if (alphaTest || alphaBlend || source.bpp == 8 || cached) {
		GLint previousTexture = 0;
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
		glBindTexture(GL_TEXTURE_2D, texture);
		const GLint filter = alphaTest || alphaBlend || source.bpp == 8 ? GL_NEAREST : GL_LINEAR;
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
		glBindTexture(GL_TEXTURE_2D, previousTexture);
	}
	bindFramebuffer(m_sceneFramebuffer);
	glViewport(0, 0, m_sceneWidth, m_sceneHeight);
	glEnable(GL_SCISSOR_TEST);
	if (standardBlend) {
		glEnable(GL_BLEND);
		glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else
		glDisable(GL_BLEND);
	glDisable(GL_DITHER);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SAMPLE_COVERAGE);
	glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	m_shader.setFramebufferResolution(m_sceneWidth, m_sceneHeight);
	GLuint destination = 0;
	if (exactBlend) {
		glGenTextures(1, &destination);
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, destination);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		if (destination)
			glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, m_sceneWidth, m_sceneHeight, 0);
		glActiveTexture(GL_TEXTURE0);
	}
	bool success = (!exactBlend || destination) && glGetError() == GL_NO_ERROR;
	if (success && exactBlend)
		recordEGLTraffic(eglTrafficStats().sceneCopyBytes, eglTrafficStats().sceneCopyOps,
			static_cast<uint64_t>(m_sceneWidth) * m_sceneHeight * 4);
	for (const eRect &rect : clip.rects) {
		if (!success)
			break;
		if (!rect.empty()) {
			glScissor(rect.left(), rect.top(), rect.width(), rect.height());
			success = exactBlend ?
				m_shader.drawExactBlend(x, y, source.x, source.y, texture, destination, m_sceneWidth, m_sceneHeight) :
				m_shader.drawTexture(x, y, source.x, source.y, texture, 1.0f, 0.0f, 0,
					0.0f, 0.0f, 1.0f, 1.0f, gTextureShader::alphaTestMode(alphaTest, false, source.bpp == 8),
					source.bpp == 8 && !source.clut.data);
		}
	}
	m_shader.setResolution(m_outputWidth, m_outputHeight);
	glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
	if (!scissorEnabled)
		glDisable(GL_SCISSOR_TEST);
	if (blendEnabled)
		glEnable(GL_BLEND);
	else
		glDisable(GL_BLEND);
	if (standardBlend) {
		glBlendFuncSeparate(blendSrcRgb, blendDstRgb, blendSrcAlpha, blendDstAlpha);
		glBlendEquationSeparate(blendEquationRgb, blendEquationAlpha);
	}
	if (ditherEnabled)
		glEnable(GL_DITHER);
	if (depthEnabled)
		glEnable(GL_DEPTH_TEST);
	if (stencilEnabled)
		glEnable(GL_STENCIL_TEST);
	if (cullEnabled)
		glEnable(GL_CULL_FACE);
	if (sampleCoverageEnabled)
		glEnable(GL_SAMPLE_COVERAGE);
	if (alphaCoverageEnabled)
		glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
	glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
	if (!cached)
		glDeleteTextures(1, &texture);
	else if (!alphaBlend) {
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, 0);
	}
	if (destination)
		glDeleteTextures(1, &destination);
	if (alphaBlend) {
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, texture0);
		if (exactBlend) {
			glActiveTexture(GL_TEXTURE1);
			glBindTexture(GL_TEXTURE_2D, texture1);
		}
		glActiveTexture(activeTexture);
	}
	const GLenum error = glGetError();
	if (!success || error != GL_NO_ERROR) {
		m_sceneValid = false;
		eWarning("[gEGLRenderer] scene blit failed or GL state could not be restored: 0x%x", error);
		return false;
	}
	return true;
}

bool gEGLRenderer::drawGlyph(const gUnmanagedSurface &glyph, int x, int y, const uint32_t *lut, const gRegion &clip)
{
	if (!m_glyphLutReady || !currentContext("drawGlyph") || !m_sceneValid || !lut ||
		glyph.bpp != 8 || !glyph.data || glyph.x <= 0 || glyph.y <= 0 || glyph.stride < glyph.x)
		return false;
	const uint8_t *data = static_cast<const uint8_t *>(glyph.data);
	// FNV-1a over the mask so identical glyphs share one atlas entry.
	glyph_key_t key = 1469598103934665603ULL;
	auto mix = [&key](uint64_t value) {
		key ^= value;
		key *= 1099511628211ULL;
	};
	mix(static_cast<uint64_t>(glyph.x));
	mix(static_cast<uint64_t>(glyph.y));
	mix(static_cast<uint64_t>(glyph.stride));
	for (int row = 0; row < glyph.y; ++row)
		for (int col = 0; col < glyph.x; ++col)
			mix(data[row * glyph.stride + col]);

	glyph_uv uv;
	if (!m_glyphAtlas.getGlyph(key, uv) &&
		!m_glyphAtlas.addGlyph(key, glyph.x, glyph.y, glyph.stride, data, uv, true))
		return false;
	// The atlas may have grown or reset: upload before the UVs are used.
	if (!syncGlyphAtlas())
		return false;

	GLint scissor[4] = {};
	GLint activeTexture = 0, texture0 = 0;
	GLboolean colorMask[4] = {};
	glGetIntegerv(GL_SCISSOR_BOX, scissor);
	glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
	glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture0);
	const bool scissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
	const bool blendEnabled = glIsEnabled(GL_BLEND);
	if (glGetError() != GL_NO_ERROR) {
		glActiveTexture(activeTexture);
		eWarning("[gEGLRenderer] cannot save GL state for glyph draw");
		return false;
	}

	float lutFloats[16 * 4];
	for (int i = 0; i < 16; ++i) {
		// gRGB layout: b in bits 0..7, g in 8..15, r in 16..23, alpha in 24..31.
		lutFloats[i * 4 + 0] = ((lut[i] >> 16) & 0xFF) / 255.0f;
		lutFloats[i * 4 + 1] = ((lut[i] >> 8) & 0xFF) / 255.0f;
		lutFloats[i * 4 + 2] = (lut[i] & 0xFF) / 255.0f;
		lutFloats[i * 4 + 3] = ((lut[i] >> 24) & 0xFF) / 255.0f;
	}

	bindFramebuffer(m_sceneFramebuffer);
	glViewport(0, 0, m_sceneWidth, m_sceneHeight);
	glEnable(GL_SCISSOR_TEST);
	glDisable(GL_BLEND);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glBindTexture(GL_TEXTURE_2D, m_glyphTexture);
	m_glyphLut.setFramebufferResolution(m_sceneWidth, m_sceneHeight);
	m_glyphLut.setLut(lutFloats);
	bool success = glGetError() == GL_NO_ERROR;
	for (const eRect &rect : clip.rects) {
		if (!success)
			break;
		if (rect.empty())
			continue;
		glScissor(rect.left(), rect.top(), rect.width(), rect.height());
		m_glyphLut.drawGlyph(static_cast<float>(x), static_cast<float>(y), uv);
		success = glGetError() == GL_NO_ERROR;
	}

	glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
	if (!scissorEnabled)
		glDisable(GL_SCISSOR_TEST);
	if (blendEnabled)
		glEnable(GL_BLEND);
	glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
	glBindTexture(GL_TEXTURE_2D, texture0);
	glActiveTexture(activeTexture);
	const GLenum error = glGetError();
	if (!success || error != GL_NO_ERROR) {
		m_glyphLutReady = false;
		eWarning("[gEGLRenderer] glyph draw failed, text stays on the CPU: 0x%x", error);
		return false;
	}
	recordEGLTraffic(eglTrafficStats().glyphDrawPixels, eglTrafficStats().glyphDrawOps,
		static_cast<uint64_t>(glyph.x) * static_cast<uint64_t>(glyph.y));
	return true;
}

bool gEGLRenderer::updateScene(const gUnmanagedSurface &surface, const gRegion &clip)
{
	if (!currentContext("updateScene") || !m_sceneValid || !validSceneSurface(surface) ||
		surface.x != m_sceneWidth || surface.y != m_sceneHeight) {
		eWarning("[gEGLRenderer] scene update requires a matching 32-bit surface");
		return false;
	}
	size_t bytes = 0;
	if (!sceneRegionBytes(clip, surface.x, surface.y, bytes)) {
		eWarning("[gEGLRenderer] invalid scene update region");
		return false;
	}
	if (!bytes)
		return true;
	std::unique_ptr<uint8_t[]> pixels(new (std::nothrow) uint8_t[bytes]);
	if (!pixels) {
		eWarning("[gEGLRenderer] cannot allocate scene update buffer");
		return false;
	}
	size_t offset = 0;
	const uint8_t *source = static_cast<const uint8_t *>(surface.data);
	for (const eRect &rect : clip.rects) {
		if (rect.empty())
			continue;
		for (int y = rect.top(); y < rect.bottom(); ++y) {
			const uint8_t *row = source + static_cast<size_t>(y) * surface.stride + static_cast<size_t>(rect.left()) * 4;
			for (int x = 0; x < rect.width(); ++x) {
				uint32_t pixel;
				std::memcpy(&pixel, row + static_cast<size_t>(x) * 4, sizeof(pixel));
				pixels[offset++] = (pixel >> 16) & 0xff;
				pixels[offset++] = (pixel >> 8) & 0xff;
				pixels[offset++] = pixel & 0xff;
				pixels[offset++] = pixel >> 24;
			}
		}
	}
	GLint previousTexture = 0, unpackAlignment = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpackAlignment);
	if (glGetError() != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] cannot save GL state for scene update");
		return false;
	}
	glBindTexture(GL_TEXTURE_2D, m_sceneTexture);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	offset = 0;
	for (const eRect &rect : clip.rects) {
		if (rect.empty())
			continue;
		glTexSubImage2D(GL_TEXTURE_2D, 0, rect.left(), rect.top(), rect.width(), rect.height(),
			GL_RGBA, GL_UNSIGNED_BYTE, pixels.get() + offset);
		offset += static_cast<size_t>(rect.width()) * rect.height() * 4;
	}
	const GLenum error = glGetError();
	glPixelStorei(GL_UNPACK_ALIGNMENT, unpackAlignment);
	glBindTexture(GL_TEXTURE_2D, previousTexture);
	const GLenum restoreError = glGetError();
	if (error != GL_NO_ERROR || restoreError != GL_NO_ERROR) {
		m_sceneValid = false;
		eWarning("[gEGLRenderer] scene update failed: 0x%x, restore 0x%x", error, restoreError);
		return false;
	}
	recordEGLTraffic(eglTrafficStats().sceneUploadBytes, eglTrafficStats().sceneUploadOps, bytes);
	return true;
}

bool gEGLRenderer::readScene(gUnmanagedSurface &surface, const gRegion &clip)
{
	if (!currentContext("readScene") || !m_sceneValid || !validSceneSurface(surface) ||
		surface.x != m_sceneWidth || surface.y != m_sceneHeight) {
		eWarning("[gEGLRenderer] scene readback requires a matching 32-bit surface");
		return false;
	}
	size_t bytes = 0;
	if (!sceneRegionBytes(clip, surface.x, surface.y, bytes)) {
		eWarning("[gEGLRenderer] invalid scene readback region");
		return false;
	}
	if (!bytes)
		return true;
	eRect bounds;
	const bool compact = compactSceneReadback(clip, bytes, bounds);
	const size_t readBytes = compact ? static_cast<size_t>(bounds.width()) * bounds.height() * 4 : bytes;
	std::unique_ptr<uint8_t[]> pixels(new (std::nothrow) uint8_t[readBytes]);
	if (!pixels) {
		eWarning("[gEGLRenderer] cannot allocate scene readback buffer");
		return false;
	}
	GLint packAlignment = 0;
	glGetIntegerv(GL_PACK_ALIGNMENT, &packAlignment);
	if (glGetError() != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] cannot save GL state for scene readback");
		return false;
	}
	bindFramebuffer(m_sceneFramebuffer);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	size_t offset = 0;
	if (compact)
		glReadPixels(bounds.left(), bounds.top(), bounds.width(), bounds.height(), GL_RGBA, GL_UNSIGNED_BYTE, pixels.get());
	else
		for (const eRect &rect : clip.rects) {
			if (rect.empty())
				continue;
			glReadPixels(rect.left(), rect.top(), rect.width(), rect.height(), GL_RGBA, GL_UNSIGNED_BYTE,
				pixels.get() + offset);
			offset += static_cast<size_t>(rect.width()) * rect.height() * 4;
		}
	const GLenum error = glGetError();
	glPixelStorei(GL_PACK_ALIGNMENT, packAlignment);
	const GLenum restoreError = glGetError();
	if (error != GL_NO_ERROR || restoreError != GL_NO_ERROR) {
		m_sceneValid = false;
		eWarning("[gEGLRenderer] scene readback failed: 0x%x, restore 0x%x", error, restoreError);
		return false;
	}
	recordEGLTraffic(eglTrafficStats().sceneReadBytes, eglTrafficStats().sceneReadOps, readBytes);
	offset = 0;
	for (const eRect &rect : clip.rects) {
		if (rect.empty())
			continue;
		for (int y = rect.top(); y < rect.bottom(); ++y) {
			uint8_t *row = static_cast<uint8_t *>(surface.data) +
				static_cast<size_t>(y) * surface.stride + static_cast<size_t>(rect.left()) * 4;
			if (compact)
				offset = (static_cast<size_t>(y - bounds.top()) * bounds.width() + rect.left() - bounds.left()) * 4;
			for (int x = 0; x < rect.width(); ++x) {
				const uint8_t *rgba = pixels.get() + offset;
				const uint32_t argb = (static_cast<uint32_t>(rgba[3]) << 24) |
					(static_cast<uint32_t>(rgba[0]) << 16) | (static_cast<uint32_t>(rgba[1]) << 8) | rgba[2];
				std::memcpy(row + static_cast<size_t>(x) * 4, &argb, sizeof(argb));
				offset += 4;
			}
		}
	}
	return true;
}

bool gEGLRenderer::readScene(gUnmanagedSurface &surface)
{
	if (!validSceneSurface(surface)) {
		eWarning("[gEGLRenderer] scene readback requires a valid surface");
		return false;
	}
	return readScene(surface, gRegion(eRect(0, 0, surface.x, surface.y)));
}

bool gEGLRenderer::drawScene(float x, float y, float width, float height)
{
	if (!currentContext("drawScene") || !m_sceneValid ||
		!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
		width <= 0 || height <= 0) {
		eWarning("[gEGLRenderer] cannot draw the scene");
		return false;
	}
	bindScreen();
	return m_shader.drawTexture(x, y, width, height, m_sceneTexture, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, false);
}

bool gEGLRenderer::drawRetainedRect(GLuint texture, int textureWidth, int textureHeight, const eRect &dest,
	const eRect &source, float alpha)
{
	if (!currentContext("drawRetainedRect") || !texture || textureWidth <= 0 || textureHeight <= 0 ||
		dest.empty() || source.empty() || source.left() < 0 || source.top() < 0 ||
		source.right() > textureWidth || source.bottom() > textureHeight || !(alpha >= 0.0f && alpha <= 1.0f)) {
		eWarning("[gEGLRenderer] cannot draw the retained rectangle");
		return false;
	}
	bindScreen();
	return m_shader.drawTexture(dest.left(), dest.top(), dest.width(), dest.height(), texture, alpha, 0, 0,
		static_cast<float>(source.left()) / textureWidth, static_cast<float>(source.top()) / textureHeight,
		static_cast<float>(source.right()) / textureWidth, static_cast<float>(source.bottom()) / textureHeight,
		gTextureShader::alphaTestOff, false);
}

bool gEGLRenderer::drawClippedRetainedRect(GLuint texture, int textureWidth, int textureHeight, const eRect &area,
	const gRoundedClip &clip)
{
	if (!currentContext("drawClippedRetainedRect") || !texture || textureWidth <= 0 || textureHeight <= 0 ||
		area.empty() || area.left() < 0 || area.top() < 0 || area.right() > textureWidth ||
		area.bottom() > textureHeight || clip.first.empty() || clip.second.empty() ||
		!std::isfinite(clip.radius) || clip.radius < 0.0f) {
		eWarning("[gEGLRenderer] cannot draw the clipped retained rectangle");
		return false;
	}
	bindScreen();
	return m_shader.drawClippedCopy(area, texture, static_cast<float>(area.left()) / textureWidth,
		static_cast<float>(area.top()) / textureHeight, static_cast<float>(area.right()) / textureWidth,
		static_cast<float>(area.bottom()) / textureHeight, clip);
}

GLuint gEGLRenderer::uploadPixmapTexture(const gUnmanagedSurface &surface)
{
	if (!currentContext("uploadPixmapTexture"))
		return 0;
	GLuint texture = uploadSurfaceTexture(surface);
	if (!texture)
		return 0;
	// Interpolation would give transparent pixels next to opaque ones a little alpha,
	// which is enough to pass the alpha test.
	GLint previousTexture = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glBindTexture(GL_TEXTURE_2D, previousTexture);
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] cannot prepare the pixmap texture: 0x%x", error);
		glDeleteTextures(1, &texture);
		return 0;
	}
	return texture;
}

bool gEGLRenderer::drawRetainedContent(GLuint texture, int textureWidth, int textureHeight, const eRect &area,
	const gRowBackground &background)
{
	if (!currentContext("drawRetainedContent") || !texture || textureWidth <= 0 || textureHeight <= 0 ||
		area.empty() || area.left() < 0 || area.top() < 0 || area.right() > textureWidth ||
		area.bottom() > textureHeight || !background.texture || background.rect.empty()) {
		eWarning("[gEGLRenderer] cannot draw the retained row content");
		return false;
	}
	bindScreen();
	return m_shader.drawContentCopy(area, texture, static_cast<float>(area.left()) / textureWidth,
		static_cast<float>(area.top()) / textureHeight, static_cast<float>(area.right()) / textureWidth,
		static_cast<float>(area.bottom()) / textureHeight, background);
}

bool gEGLRenderer::drawPixmapTexture(GLuint texture, const eRect &dest, const eRect &clip, int alphaTest,
	float radius, uint8_t edges)
{
	if (!currentContext("drawPixmapTexture") || !texture || dest.empty()) {
		eWarning("[gEGLRenderer] cannot draw the pixmap texture");
		return false;
	}
	const eRect area = dest & clip & eRect(0, 0, m_outputWidth, m_outputHeight);
	if (area.empty())
		return true;
	bindScreen();
	const float width = dest.width(), height = dest.height();
	return m_shader.drawTexture(area.left(), area.top(), area.width(), area.height(), texture, 1, radius, edges,
		(area.left() - dest.left()) / width, (area.top() - dest.top()) / height,
		(area.right() - dest.left()) / width, (area.bottom() - dest.top()) / height, alphaTest, false,
		clip.left(), clip.top(), clip.width(), clip.height());
}

bool gEGLRenderer::drawRoundedRect(const eRect &dest, float radius, const gRGB *colors, int count, bool vertical,
	uint8_t edges)
{
	if (!currentContext("drawRoundedRect") || !m_advancedReady || dest.empty() || !colors ||
		count < 1 || count > 16 || !std::isfinite(radius) || radius < 0.0f) {
		eWarning("[gEGLRenderer] cannot draw the rounded rectangle");
		return false;
	}
	bindScreen();
	return m_advancedShader.drawRoundedRect(static_cast<float>(dest.left()), static_cast<float>(dest.top()),
		static_cast<float>(dest.width()), static_cast<float>(dest.height()), radius, colors, count, vertical, edges);
}

bool gEGLRenderer::destroyScene()
{
	if (!currentContext("destroyScene"))
		return false;
	// Deleting the bound framebuffer makes the context fall back to the default one.
	if (m_boundFramebuffer == m_sceneFramebuffer)
		m_boundFramebuffer = 0;
	if (m_sceneFramebuffer)
		glDeleteFramebuffers(1, &m_sceneFramebuffer);
	if (m_sceneTexture)
		glDeleteTextures(1, &m_sceneTexture);
	m_sceneFramebuffer = m_sceneTexture = 0;
	m_sceneWidth = m_sceneHeight = 0;
	m_sceneValid = false;
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR)
		eWarning("[gEGLRenderer] scene cleanup failed: 0x%x", error);
	return error == GL_NO_ERROR;
}

bool gEGLRenderer::captureFrame(const gUnmanagedSurface &surface)
{
	if (!currentContext("captureFrame") || !validSceneSurface(surface) || !discardFrames())
		return false;
	m_previousFrame = uploadSurfaceTexture(surface);
	return m_previousFrame != 0;
}

bool gEGLRenderer::copySceneRegion(int x, int y, int width, int height, GLuint &texture)
{
	texture = 0;
	if (!currentContext("copySceneRegion") || !m_sceneValid)
		return false;
	bindFramebuffer(m_sceneFramebuffer);
	GLuint copy = 0;
	glGenTextures(1, &copy);
	glBindTexture(GL_TEXTURE_2D, copy);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, x, y, width, height, 0);
	glBindTexture(GL_TEXTURE_2D, 0);
	const GLenum error = glGetError();
	if (!copy || error != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] scene frame capture failed: 0x%x", error);
		if (copy)
			glDeleteTextures(1, &copy);
		return false;
	}
	recordEGLTraffic(eglTrafficStats().sceneCopyBytes, eglTrafficStats().sceneCopyOps,
		static_cast<uint64_t>(width) * height * 4);
	texture = copy;
	return true;
}

bool gEGLRenderer::copySceneTexture(GLuint &texture)
{
	return copySceneRegion(0, 0, m_sceneWidth, m_sceneHeight, texture);
}

bool gEGLRenderer::captureSceneRect(const eRect &rect, GLuint &texture)
{
	texture = 0;
	if (!m_sceneValid || rect.empty() || rect.left() < 0 || rect.top() < 0 ||
		rect.right() > m_sceneWidth || rect.bottom() > m_sceneHeight)
		return false;
	return copySceneRegion(rect.left(), rect.top(), rect.width(), rect.height(), texture);
}

bool gEGLRenderer::captureSceneFrame(const gUnmanagedSurface &surface)
{
	if (!currentContext("captureSceneFrame") || !m_sceneValid || surface.x != m_sceneWidth ||
		surface.y != m_sceneHeight || !discardFrames())
		return false;
	GLuint texture = 0;
	if (!copySceneFrame(texture))
		return false;
	m_previousFrame = texture;
	return true;
}

bool gEGLRenderer::captureSceneCopy(GLuint &texture)
{
	return copySceneTexture(texture);
}

void gEGLRenderer::releaseSceneCopy(GLuint &texture)
{
	if (texture && currentContext("releaseSceneCopy"))
		glDeleteTextures(1, &texture);
	texture = 0;
}

bool gEGLRenderer::prepareTransition(const gUnmanagedSurface &surface)
{
	if (!currentContext("prepareTransition") || !m_previousFrame || m_nextFrame || !validSceneSurface(surface))
		return false;
	m_nextFrame = uploadSurfaceTexture(surface);
	return m_nextFrame != 0;
}

// Transition frames fill the screen like an uploaded surface, so they are filtered like one.
bool gEGLRenderer::copySceneFrame(GLuint &texture)
{
	if (!copySceneTexture(texture))
		return false;
	GLint previousTexture = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glBindTexture(GL_TEXTURE_2D, previousTexture);
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gEGLRenderer] cannot prepare the scene frame: 0x%x", error);
		glDeleteTextures(1, &texture);
		texture = 0;
		return false;
	}
	return true;
}

bool gEGLRenderer::prepareSceneTransition()
{
	if (!currentContext("prepareSceneTransition") || !m_previousFrame || m_nextFrame)
		return false;
	GLuint texture = 0;
	if (!copySceneFrame(texture))
		return false;
	m_nextFrame = texture;
	return true;
}

bool gEGLRenderer::drawTransition(float x, float y, float width, float height, float progress)
{
	if (!currentContext("drawTransition") || !m_previousFrame || !m_nextFrame ||
		!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
		width <= 0 || height <= 0 || !(progress >= 0.0f && progress <= 1.0f)) {
		eWarning("[gEGLRenderer] cannot draw the transition");
		return false;
	}
	bindScreen();
	return m_shader.drawTexture(x, y, width, height, m_nextFrame, 1, 0, 0, 0, 0, 1, 1,
		gTextureShader::alphaTestOff, false, 0, 0, -1, -1, false,
		progress < 1.0f ? m_previousFrame : 0, progress);
}

bool gEGLRenderer::discardFrames()
{
	if (!hasFrames())
		return true;
	if (!currentContext("discardFrames"))
		return false;
	const GLuint textures[] = {m_previousFrame, m_nextFrame};
	glDeleteTextures(2, textures);
	m_previousFrame = m_nextFrame = 0;
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR)
		eWarning("[gEGLRenderer] transition cleanup failed: 0x%x", error);
	return error == GL_NO_ERROR;
}

bool gEGLRenderer::release()
{
	if (m_context == EGL_NO_CONTEXT)
		return true;
	if (!currentContext("release"))
		return false;
	const bool framesReleased = discardFrames();
	const bool sceneReleased = destroyScene();
	const bool cacheCleared = m_cache.clear();
	if (m_glyphTexture)
		glDeleteTextures(1, &m_glyphTexture);
	m_glyphTexture = 0;
	m_uploadedAtlas = nullptr;
	m_glyphLut.release();
	m_glyphLutReady = false;
	m_textShader.release();
	m_glyphAtlas.release();
	m_textReady = false;
	m_advancedShader.release();
	m_advancedReady = false;
	m_shader.release();
	const GLenum error = glGetError();
	if (error != GL_NO_ERROR)
		eWarning("[gEGLRenderer] failed to release shader: 0x%x", error);
	m_context = EGL_NO_CONTEXT;
	m_owner = std::thread::id();
	return framesReleased && sceneReleased && cacheCleared && error == GL_NO_ERROR;
}

bool gEGLRenderer::contextLost()
{
	if (m_context == EGL_NO_CONTEXT)
		return true;
	if (!onOwnerThread("contextLost"))
		return false;
	m_cache.contextLost();
	// The CPU atlas survives; only the GL objects are forgotten and re-uploaded.
	m_glyphLut.release(false);
	m_glyphLutReady = false;
	m_textShader.release(false);
	m_glyphTexture = 0;
	m_uploadedAtlas = nullptr;
	m_textReady = false;
	m_advancedShader.release(false);
	m_advancedReady = false;
	m_shader.release(false);
	m_previousFrame = m_nextFrame = 0;
	m_sceneFramebuffer = m_sceneTexture = 0;
	m_sceneWidth = m_sceneHeight = 0;
	m_sceneValid = false;
	m_context = EGL_NO_CONTEXT;
	m_owner = std::thread::id();
	return true;
}

bool gEGLRenderer::syncGlyphAtlas()
{
	if (!m_textReady || !currentContext("syncGlyphAtlas"))
		return false;
	gPixmap *pixmap = m_glyphAtlas.getPixmap();
	if (!pixmap || !pixmap->surface)
		return false;
	const int width = pixmap->surface->x;
	const int height = pixmap->surface->y;
	const int stride = pixmap->surface->stride;
	const uint8_t *data = static_cast<const uint8_t *>(pixmap->surface->data);
	gPixmap *uploaded = m_uploadedAtlas;
	const bool reallocated = !m_glyphTexture || uploaded != pixmap;

	GLint previousTexture = 0;
	GLint previousAlignment = 4;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
	if (!m_glyphTexture)
		glGenTextures(1, &m_glyphTexture);
	glBindTexture(GL_TEXTURE_2D, m_glyphTexture);
	// One row per call: GLES2 has no UNPACK_ROW_LENGTH, so stride is applied manually.
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

	uint64_t uploadedBytes = 0;
	auto upload = [&](int x, int y, int w, int h) {
		for (int row = y; row < y + h; ++row)
			glTexSubImage2D(GL_TEXTURE_2D, 0, x, row, w, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE,
				data + row * stride + x);
		uploadedBytes += static_cast<uint64_t>(w) * h;
	};
	if (reallocated) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, width, height, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, nullptr);
		upload(0, 0, width, height);
	} else {
		for (const eRect &rect : m_glyphAtlas.getDirtyRects())
			upload(rect.left(), rect.top(), rect.width(), rect.height());
	}

	const GLenum error = glGetError();
	glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
	glBindTexture(GL_TEXTURE_2D, previousTexture);
	if (error != GL_NO_ERROR) {
		// Force a full upload on the next sync.
		m_uploadedAtlas = nullptr;
		eWarning("[gEGLRenderer] glyph atlas upload failed: 0x%x", error);
		return false;
	}
	if (uploadedBytes)
		recordEGLTraffic(eglTrafficStats().atlasUploadBytes, eglTrafficStats().atlasUploadOps, uploadedBytes);
	m_uploadedAtlas = pixmap;
	m_glyphAtlas.clearDirty();
	return true;
}

