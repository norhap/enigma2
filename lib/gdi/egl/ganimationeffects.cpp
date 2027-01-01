#include <lib/gdi/egl/ganimationeffects.h>

#include <cmath>

bool composeSelectionBar(gEGLRenderer &renderer, const gSelectionBarStyle &style, GLuint before, GLuint after,
	int width, int height, const eRect &from, const eRect &to, float progress)
{
	if (!before || !after || width <= 0 || height <= 0 || style.colors.empty() || style.colors.size() > 16 ||
		!std::isfinite(progress))
		return false;
	if (progress < 0.0f)
		progress = 0.0f;
	else if (progress > 1.0f)
		progress = 1.0f;

	const eRect screen(0, 0, width, height);
	const int x = from.left() + static_cast<int>((to.left() - from.left()) * progress);
	const int y = from.top() + static_cast<int>((to.top() - from.top()) * progress);
	const eRect moving(x, y, from.width(), from.height());

	// The copies are plain overwrites; only the bar itself is blended.
	glDisable(GL_BLEND);
	auto copy = [&renderer, &screen, width, height](GLuint texture, const eRect &rect) {
		const eRect area = rect & screen;
		return area.empty() || renderer.drawRetainedRect(texture, width, height, area, area, 1.0f);
	};
	// Copies are drawn first so the bar, drawn last, stays visible over them.
	if (!copy(after, from | to) || !copy(before, to) || !copy(before, moving & from) || !copy(after, moving & to))
		return false;

	return renderer.drawRoundedRect(moving, style.radius, style.colors.data(), static_cast<int>(style.colors.size()),
		style.vertical);
}
