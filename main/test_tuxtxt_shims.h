#pragma once

#include <lib/components/tuxtxtapp.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/driver/rc.h>
#include <lib/gdi/lcd.h>
#include <lib/gdi/fb.h>
#include <lib/gui/ewidget.h>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/python/python.h>

class TestTuxtxtFramebuffer
{
public:
	static TestTuxtxtFramebuffer *getInstance();
	int lock();
	void unlock();
	bool unlockForEGL();
};

class TestTuxtxtLCD
{
public:
	static TestTuxtxtLCD *getInstance();
	int lock();
	void unlock();
	void update();
};

#define fbClass TestTuxtxtFramebuffer
#define eDBoxLCD TestTuxtxtLCD
