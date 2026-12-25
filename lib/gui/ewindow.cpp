#include <lib/gui/ewindow.h>
#include <lib/gui/ewidgetdesktop.h>

#include <lib/gui/ewindowstyle.h>
#include <lib/gui/ewindowstyleskinned.h>

#include <lib/gdi/epng.h>
#include <lib/gdi/gmaindc.h>
#ifdef ENABLE_GLES_SHADERS
#include <lib/gdi/egl/gegl_dc.h>
#endif

int eWindow::m_has_animation_mode = -1;

static bool usesEGLFade()
{
#ifdef ENABLE_GLES_SHADERS
	ePtr<gMainDC> dc;
	return gMainDC::getInstance(dc) == 0 && findEGLDC(dc.operator->()) != nullptr;
#else
	return false;
#endif
}

eWindow::eWindow(eWidgetDesktop *desktop, int z): eWidget(0)
{
	m_flags = 0;

	// check animation_mode once
	if(eWindow::m_has_animation_mode==-1) {
		if (::access("/proc/stb/fb/animation_mode", R_OK) < 0)
		{
			eDebug("[eWindow] animation mode not supported");
			eWindow::m_has_animation_mode=0;
		}
		else {
			eDebug("[eWindow] animation mode supported");
			eWindow::m_has_animation_mode=1;
		}
	}
	setAnimationMode(0x11);

	m_desktop = desktop;
	loadStyle();

	setZPosition(z); /* must be done before addRootWidget */

		/* we are the parent for the child window. */
		/* as we are in the constructor, this is thread safe. */
	m_child = this;
	m_child = new eWidget(this);
	desktop->addRootWidget(this);
}

eWindow::~eWindow()
{
	m_desktop->removeRootWidget(this);
	m_child->destruct();
}

void eWindow::loadStyle()
{
		/* ask style manager for current style */
	ePtr<eWindowStyleManager> mgr;
	eWindowStyleManager::getInstance(mgr);

	ePtr<eWindowStyle> style;
	if (mgr)
		mgr->getStyle(m_desktop->getStyleID(), style);

		/* when there is either no style manager or no style, revert to simple style. */
	if (!style)
		style = new eWindowStyleSimple();

	setStyle(style);
}

void eWindow::resetSkin()
{
	/* Drop what the previous skin set on a window which outlives it. New child
	   widgets inherit the style from m_child, so it needs the new one as well. */
	loadStyle();
	ePtr<eWindowStyle> style;
	getStyle(style);
	m_child->setStyle(style);
	clearBackgroundColor();
	m_child->clearBackgroundColor();
	clearBackgroundGradient();
	m_child->clearBackgroundGradient();
	setCornerRadius(0, 0);
	setTransparent(0);
	invalidate();
}

void eWindow::setTitle(const std::string &string)
{
	if (m_title == string)
		return;
	m_title = string;
	event(evtTitleChanged);
}

std::string eWindow::getTitle() const
{
	return m_title;
}

void eWindow::setBackgroundColor(const gRGB &col)
{
		/* set background color for child, too */
	eWidget::setBackgroundColor(col);
	m_child->setBackgroundColor(col);
}

void eWindow::setFlag(int flags)
{
	const int oldFlags = m_flags;
	m_flags |= flags;
	if (flags & (wfModal | wfModalFull))
		setModal(m_flags & wfModalFull ? 2 : 1);
	borderFlagChanged(oldFlags);
}

void eWindow::clearFlag(int flags)
{
	const int oldFlags = m_flags;
	m_flags &= ~flags;
	if (flags & (wfModal | wfModalFull))
		setModal(m_flags & wfModalFull ? 2 : (m_flags & wfModal ? 1 : 0));
	borderFlagChanged(oldFlags);
}

void eWindow::borderFlagChanged(int oldFlags)
{
	/* Relayout an already sized window (skin reload) when wfNoBorder toggles. */
	const eSize clientSize = csize();
	if (!((oldFlags ^ m_flags) & wfNoBorder) || clientSize.width() <= 0 || clientSize.height() <= 0)
		return;
	resize(clientSize);
	invalidate();
}

int eWindow::event(int event, void *data, void *data2)
{
	switch (event)
	{
	case evtWillChangeSize:
	{
		eSize &new_size = *static_cast<eSize*>(data);
		eSize &offset = *static_cast<eSize*>(data2);
		if (!(m_flags & wfNoBorder))
		{
			ePtr<eWindowStyle> style;
			if (!getStyle(style))
			{
//			eDebug("[eWindow] evtWillChangeSize to %d %d", new_size.width(), new_size.height());
				style->handleNewSize(this, new_size, offset);
			}
		}
		else
		{
			/* No decoration: drop the inset left over from a bordered layout. */
			m_child->move(ePoint(0, 0));
			m_child->resize(new_size);
		}
		break;
	}
	case evtPaint:
	{
		if (!(m_flags & wfNoBorder))
		{
			ePtr<eWindowStyle> style;
			if (!getStyle(style))
			{
				gPainter &painter = *static_cast<gPainter*>(data2);
				style->paintWindowDecoration(this, painter, m_title);
			}
		}
		return 0;
	}
	case evtTitleChanged:
			/* m_visible_region contains, in contrast to m_visible_with_childs,
			   only the decoration. though repainting the whole decoration is bad,
			   repainting the whole window is even worse. */
		invalidate(m_visible_region);
		break;
	default:
		break;
	}
	return eWidget::event(event, data, data2);
}

void eWindow::show()
{
	/* With EGL, skip calls that do not change visibility: the next unrelated
	   repaint would otherwise be delayed by a fade nobody can see. */
	if ((m_animation_mode & 0x01) && !(isVisible() && usesEGLFade()))
		m_desktop->sendShow(position(), size());
	eWidget::show();
}

void eWindow::hide()
{
	if ((m_animation_mode & 0x10) && (isVisible() || !usesEGLFade()))
		m_desktop->sendHide(position(), size());
	eWidget::hide();
}

void eWindow::setAnimationMode(int mode)
{
	/*
	 * 0x00 = animation off
	 * 0x01 = show on
	 * 0x10 = hide on
	 * 0x11 = animation on
	 */
	m_animation_mode = (eWindow::m_has_animation_mode==1 || usesEGLFade()) ? mode : 0;
}

void eWindow::setBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	/* set background gradient for child, too */
	eWidget::setBackgroundGradient(startcolor, midcolor, endcolor, direction, alphablend);
	m_child->setBackgroundGradient(startcolor, midcolor, endcolor, direction, alphablend);
}

void eWindow::setCornerRadius(int radius, uint8_t edges)
{
	/* set corner radius for child, too */
	eWidget::setCornerRadius(radius, edges);
	m_child->setCornerRadius(radius, edges);
}
