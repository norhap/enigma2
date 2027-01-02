#include <lib/gdi/egl/ganimationeffects.h>
#include <lib/gdi/egl/ganimationstyles.h>
#include <lib/gdi/drawing.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

GLuint uploadSelectionGradient(gEGLRenderer &renderer, const gSelectionBarStyle &style, const eSize &row)
{
	const size_t count = style.colors.size();
	const int length = style.vertical ? row.height() : row.width();
	if (style.pixmap || (count != 2 && count != 3) || length <= 0 ||
		std::any_of(style.colors.begin(), style.colors.end(), [](const gRGB &color) { return color.a; }))
		return 0;
	// The same buffer as the software gradient of the row.
	uint32_t *line = count == 2 || style.colors[1] == style.colors[2] ?
		createGradientBuffer2(length, style.colors[0], style.colors[1]) : createGradientBuffer3(length, style.colors);
	if (!line)
		return 0;
	gUnmanagedSurface surface(style.vertical ? 1 : length, style.vertical ? length : 1, 32);
	surface.data = line;
	const GLuint texture = renderer.uploadPixmapTexture(surface);
	std::free(line);
	return texture;
}

bool composeSelectionBar(gEGLRenderer &renderer, const gSelectionBarStyle &style, GLuint before, GLuint after,
	int width, int height, const eRect &from, const eRect &to, const eRect &moving, const gRegion &covered,
	GLuint beforeTarget, const gSelectionBarTextures &textures)
{
	const bool pixmap = style.pixmap;
	if (!before || !after || width <= 0 || height <= 0 || style.colors.size() > 16 || moving.empty() ||
		(pixmap ? !textures.pixmap || !style.pixmap->surface || style.pixmapRect.empty() : style.colors.empty()))
		return false;

	const eRect screen(0, 0, width, height);
	// The copies are plain overwrites; only the bar itself is blended.
	glDisable(GL_BLEND);
	auto copy = [&renderer, &screen, width, height](GLuint texture, const eRect &rect) {
		const eRect area = rect & screen;
		return area.empty() || renderer.drawRetainedRect(texture, width, height, area, area, 1.0f);
	};
	if (!copy(after, screen) || !copy(beforeTarget ? beforeTarget : before, to))
		return false;

	if (!style.colors.empty() && !renderer.drawRoundedRect(moving, style.radius, style.colors.data(),
		static_cast<int>(style.colors.size()), style.vertical, style.edges))
		return false;
	const int alphaTest = pixmap ? gTextureShader::alphaTestMode(!style.pixmapBlend, false,
		style.pixmap->surface->bpp == 8) : gTextureShader::alphaTestOff;
	const auto pixmapIn = [&style](const eRect &row) {
		eRect rect = style.pixmapRect;
		rect.moveBy(row.topLeft());
		return rect;
	};
	if (pixmap) {
		if (style.pixmapBlend) {
			glEnable(GL_BLEND);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		} else
			glDisable(GL_BLEND); // the row fill above leaves it enabled
		const bool drawn = renderer.drawPixmapTexture(textures.pixmap, pixmapIn(moving), moving, alphaTest);
		glDisable(GL_BLEND);
		if (!drawn)
			return false;
	}

	if (textures.window) {
		// Next to the bar the copies already contain the window, so it is cut to the bar's outline.
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		if (!renderer.drawPixmapTexture(textures.window, textures.windowRect, moving, gTextureShader::alphaTestOff,
			style.radius, style.edges))
			return false;
	}

	// Restore the selected rows over the bar so their text and icons remain visible.
	glDisable(GL_BLEND);
	const auto copyRow = [&](GLuint texture, const eRect &row) {
		const eRect area = moving & row & screen;
		if (area.empty())
			return true;
		const gRoundedClip clip{moving, row, style.radius, style.edges};
		// A pixmap or a gradient travels with the bar, so the row's own one stays out.
		const bool gradientMoved = style.vertical ? moving.y() != row.y() : moving.x() != row.x();
		if (pixmap) {
			const gRowBackground background{textures.pixmap, pixmapIn(row), alphaTest, !style.colors.empty(),
				style.colors.empty() ? gRGB() : style.colors.front(), clip, textures.window, textures.windowRect};
			return renderer.drawRetainedContent(texture, width, height, area, background);
		}
		if (textures.gradient && gradientMoved) {
			const gRowBackground background{textures.gradient, row, gTextureShader::alphaTestOff, false, gRGB(),
				clip, textures.window, textures.windowRect};
			return renderer.drawRetainedContent(texture, width, height, area, background);
		}
		if (style.radius > 0.0f && style.edges) {
			return renderer.drawClippedRetainedRect(texture, width, height, area, clip);
		}
		return copy(texture, area);
	};
	if (!copyRow(before, from) || !copyRow(after, to))
		return false;
	for (const eRect &rect : covered.rects) {
		if (!copy(after, rect & (moving | to)))
			return false;
	}
	return true;
}

bool windowEffectRect(const eRect &source, float progress, int screen_w, int screen_h, int animation,
	gWindowEffectRect &out)
{
	if (!std::isfinite(progress) || screen_w <= 0 || screen_h <= 0 || source.empty() || animation < 0 ||
		animation >= gWindowAnimationPresetCount || windowAnimationIsStriped(animation))
		return false;
	progress = std::max(0.0f, std::min(1.0f, progress));

	const float w = static_cast<float>(source.width());
	const float h = static_cast<float>(source.height());
	const float width_ratio = w / screen_w;
	const float height_ratio = h / screen_h;
	const bool small_dialog = width_ratio < 0.68f && height_ratio < 0.68f;
	const bool large_window = width_ratio > 0.82f && height_ratio > 0.72f;
	const bool bottom_panel = source.bottom() > static_cast<int>(screen_h * 0.78f) && height_ratio < 0.42f;
	const bool top_panel = source.top() < static_cast<int>(screen_h * 0.18f) && height_ratio < 0.34f;
	const bool left_panel = source.left() < static_cast<int>(screen_w * 0.12f) && width_ratio < 0.76f && height_ratio > 0.42f;
	const bool right_panel = source.right() > static_cast<int>(screen_w * 0.88f) && width_ratio < 0.76f && height_ratio > 0.42f;

	gWindowAnimationParams params;
	params.x = static_cast<float>(source.x());
	params.y = static_cast<float>(source.y());
	params.w = w;
	params.h = h;
	params.alpha = progress;
	params.scale_x = 1.0f;
	params.scale_y = 1.0f;
	params.anchor_x = 0.5f;
	params.anchor_y = 0.5f;
	params.progress = progress;
	params.hidden = 1.0f - progress;
	params.source = &source;
	params.screen_w = static_cast<float>(screen_w);
	params.screen_h = static_cast<float>(screen_h);
	params.small_dialog = small_dialog;
	params.large_window = large_window;
	params.bottom_panel = bottom_panel;
	params.top_panel = top_panel;
	params.left_panel = left_panel;
	params.right_panel = right_panel;

	const gWindowAnimationPreset &preset = windowAnimationPreset(animation);
	if (preset.apply)
		preset.apply(params);

	float x = params.x, y = params.y, ww = params.w, hh = params.h;
	if (params.scale_x != 1.0f) {
		const float new_w = ww * params.scale_x;
		x += (ww - new_w) * params.anchor_x;
		ww = new_w;
	}
	if (params.scale_y != 1.0f) {
		const float new_h = hh * params.scale_y;
		y += (hh - new_h) * params.anchor_y;
		hh = new_h;
	}

	out.dest = eRect(static_cast<int>(x), static_cast<int>(y), std::max(1, static_cast<int>(ww)),
		std::max(1, static_cast<int>(hh)));
	out.alpha = std::max(0.0f, std::min(1.0f, params.alpha));
	return true;
}

bool composeWindowEffect(gEGLRenderer &renderer, GLuint texture, int width, int height, const eRect &source,
	float progress, int animation)
{
	if (!texture || width <= 0 || height <= 0 || source.left() < 0 || source.top() < 0 ||
		source.right() > width || source.bottom() > height)
		return false;
	gWindowEffectRect rect;
	if (!windowEffectRect(source, progress, width, height, animation, rect))
		return false;

	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	const bool drawn = renderer.drawRetainedRect(texture, width, height, rect.dest, source, rect.alpha);
	glDisable(GL_BLEND);
	return drawn;
}

bool captureCompactWindow(gEGLRenderer &renderer, const eRect &source, int animation, GLuint &texture)
{
	texture = 0;
	if (!windowAnimationIsCompact(animation) || windowAnimationIsStriped(animation))
		return false;
	return renderer.captureSceneRect(source, texture);
}

bool composeCompactWindowEffect(gEGLRenderer &renderer, GLuint texture, const eRect &source, float progress,
	int screen_w, int screen_h, int animation)
{
	if (!texture || !windowAnimationIsCompact(animation) || source.empty())
		return false;
	gWindowEffectRect rect;
	if (!windowEffectRect(source, progress, screen_w, screen_h, animation, rect))
		return false;

	// The texture holds only the window, so its source rectangle is the whole texture.
	const int width = source.width();
	const int height = source.height();
	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	const bool drawn = renderer.drawRetainedRect(texture, width, height, rect.dest, eRect(0, 0, width, height),
		rect.alpha);
	glDisable(GL_BLEND);
	return drawn;
}

