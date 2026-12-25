#include <lib/gdi/gmaindc.h>

gMainDC *gMainDC::m_instance;

ePtr<gMainDC> NewgMainDCPtr(void)
{
	ePtr<gMainDC> ptr;
	gMainDC::getInstance(ptr);
	return ptr;
}

gMainDC::gMainDC()
{
	ASSERT(m_instance == 0);
	m_instance = this;
}

gMainDC::gMainDC(gPixmap *pixmap) : gMainDC(pixmap, true)
{
}

gMainDC::gMainDC(gPixmap *pixmap, bool registerInstance) : gDC(pixmap)
{
	if (registerInstance)
	{
		ASSERT(m_instance == 0);
		m_instance = this;
	}
}

bool gMainDC::tryRegisterInstance()
{
	if (m_instance)
		return false;
	m_instance = this;
	return true;
}

bool gMainDC::unregisterInstance()
{
	if (m_instance != this)
		return false;
	m_instance = 0;
	return true;
}

gMainDC::~gMainDC()
{
	if (m_instance == this)
		m_instance = 0;
}

