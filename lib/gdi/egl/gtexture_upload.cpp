#include <lib/gdi/egl/gtexture_upload.h>
#include <lib/gdi/egl/gegl_traffic_stats.h>
#include <lib/base/eerror.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/gpixmap.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif

namespace {

// The extension is a device property, so it is queried once on the first upload.
bool hasBgraTextureFormat()
{
	static const bool supported = []() {
		const char *extensions = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
		return extensions && std::strstr(extensions, "GL_EXT_texture_format_BGRA8888") != nullptr;
	}();
	return supported;
}

}

GLuint uploadSurfaceTexture(const gUnmanagedSurface &surface)
{
	const int bytesPerPixel = surface.bpp == 32 ? 4 : surface.bpp == 16 ? 2 : surface.bpp == 8 ? 1 : 0;
	if (!surface.data || !bytesPerPixel || surface.bypp != bytesPerPixel || surface.x <= 0 ||
		surface.y <= 0 || surface.stride <= 0 ||
		surface.x > surface.stride / bytesPerPixel ||
		(surface.clut.data && (surface.clut.colors < 0 || surface.clut.colors > 256))) {
		eWarning("[gTextureUpload] invalid surface %dx%d bpp=%d stride=%d", surface.x, surface.y, surface.bpp, surface.stride);
		return 0;
	}

	GLint maxSize = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
	GLenum error = glGetError();
	if (error != GL_NO_ERROR || surface.x > maxSize || surface.y > maxSize) {
		eWarning("[gTextureUpload] texture size %dx%d exceeds GL limit %d or query failed: 0x%x", surface.x, surface.y, maxSize, error);
		return 0;
	}
	const size_t width = static_cast<size_t>(surface.x);
	const size_t height = static_cast<size_t>(surface.y);
	const size_t outputBytesPerPixel = surface.bpp == 32 || (surface.bpp == 8 && surface.clut.data) ? 4 : bytesPerPixel;
	const size_t addressLimit = static_cast<size_t>(std::numeric_limits<std::ptrdiff_t>::max());
	if (height > addressLimit / width / outputBytesPerPixel ||
		(height - 1) > (addressLimit - width * bytesPerPixel) / static_cast<size_t>(surface.stride)) {
		eWarning("[gTextureUpload] surface size exceeds addressable memory");
		return 0;
	}

	const size_t outputSize = width * height * outputBytesPerPixel;
	std::unique_ptr<uint8_t[]> bytes(new (std::nothrow) uint8_t[outputSize]);
	if (!bytes) {
		eWarning("[gTextureUpload] unable to allocate %zu bytes for texture upload", outputSize);
		return 0;
	}
	const uint8_t *source = static_cast<const uint8_t *>(surface.data);
	const void *uploadData = bytes.get();
	GLenum format = GL_RGBA;
	GLenum type = GL_UNSIGNED_BYTE;
	GLint internalFormat = GL_RGBA;
	GLint alignment = 4;

	if (surface.bpp == 32 && hasBgraTextureFormat()) {
		// 32-bit surfaces store B, G, R, A in memory, so rows can be copied without a per-pixel swizzle.
		for (size_t y = 0; y < height; ++y)
			std::memcpy(bytes.get() + y * width * 4, source + y * surface.stride, width * 4);
		internalFormat = format = GL_BGRA_EXT;
	} else if (surface.bpp == 32) {
		for (size_t y = 0; y < height; ++y) {
			const uint8_t *row = source + y * surface.stride;
			uint8_t *dst = bytes.get() + y * width * 4;
			for (size_t x = 0; x < width; ++x) {
				uint32_t pixel;
				std::memcpy(&pixel, row + x * 4, sizeof(pixel));
				dst[x * 4] = (pixel >> 16) & 0xff;
				dst[x * 4 + 1] = (pixel >> 8) & 0xff;
				dst[x * 4 + 2] = pixel & 0xff;
				dst[x * 4 + 3] = pixel >> 24;
			}
		}
	} else if (surface.bpp == 16) {
		for (size_t y = 0; y < height; ++y) {
			const uint8_t *row = source + y * surface.stride;
			for (size_t x = 0; x < width; ++x) {
				uint16_t stored;
				std::memcpy(&stored, row + x * 2, sizeof(stored));
				const uint16_t bgr = bswap_16(stored);
				const uint16_t rgb = ((bgr & 0x1f) << 11) | (bgr & 0x7e0) | (bgr >> 11);
				std::memcpy(bytes.get() + (y * width + x) * 2, &rgb, sizeof(rgb));
			}
		}
		internalFormat = format = GL_RGB;
		type = GL_UNSIGNED_SHORT_5_6_5;
		alignment = 2;
	} else if (surface.clut.data) {
		for (size_t y = 0; y < height; ++y) {
			const uint8_t *row = source + y * surface.stride;
			uint8_t *dst = bytes.get() + y * width * 4;
			for (size_t x = 0; x < width; ++x) {
				const unsigned int index = row[x];
				if (index < static_cast<unsigned int>(surface.clut.colors)) {
					const gRGB &color = surface.clut.data[index];
					dst[x * 4] = color.r;
					dst[x * 4 + 1] = color.g;
					dst[x * 4 + 2] = color.b;
					dst[x * 4 + 3] = 255 - color.a;
				} else {
					dst[x * 4] = dst[x * 4 + 1] = dst[x * 4 + 2] = index;
					dst[x * 4 + 3] = 255;
				}
			}
		}
	} else {
		for (size_t y = 0; y < height; ++y)
			std::memcpy(bytes.get() + y * width, source + y * surface.stride, width);
		internalFormat = format = GL_LUMINANCE;
		alignment = 1;
#ifdef HAVE_GLES3
		if (gles::isGLES3()) {
			internalFormat = GL_R8;
			format = GL_RED;
		}
#endif
	}

	GLint previousTexture = 0;
	GLint previousAlignment = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
	error = glGetError();
	if (error != GL_NO_ERROR) {
		eWarning("[gTextureUpload] failed to query GL state: 0x%x", error);
		return 0;
	}
	GLuint texture = 0;
	glGenTextures(1, &texture);
	if (texture) {
		glBindTexture(GL_TEXTURE_2D, texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
		glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, surface.x, surface.y, 0, format, type, uploadData);
	}
	error = glGetError();
	glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
	glBindTexture(GL_TEXTURE_2D, previousTexture);
	const GLenum restoreError = glGetError();
	if (!texture || error != GL_NO_ERROR || restoreError != GL_NO_ERROR) {
		eWarning("[gTextureUpload] upload failed: texture=%u error=0x%x restore=0x%x", texture, error, restoreError);
		if (texture)
			glDeleteTextures(1, &texture);
		return 0;
	}
	recordEGLTraffic(eglTrafficStats().textureUploadBytes, eglTrafficStats().textureUploadOps, outputSize);
	return texture;
}
