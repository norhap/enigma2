noinst_LIBRARIES += gdi/libenigma_gdi.a

gdi_libenigma_gdi_a_CXXFLAGS = -O3 $(LIBSDL_CFLAGS) $(EGL_CFLAGS) $(GLES2_CFLAGS) $(NXPL_CFLAGS) $(VUPL_CFLAGS)

gdi_libenigma_gdi_a_SOURCES = \
	gdi/accel.cpp \
	gdi/bcm.cpp \
	gdi/compositing.cpp \
	gdi/drawing.cpp \
	gdi/epng.cpp \
	gdi/erect.cpp \
	gdi/fb.cpp \
	gdi/font.cpp \
	gdi/font_arabic.cpp \
	gdi/font_arabic.h \
	gdi/gfont.cpp \
	gdi/ganimation.cpp \
	gdi/gfont_atlas.cpp \
	gdi/gfont_atlas.h \
	gdi/glcddc.cpp \
	gdi/gmaindc.cpp \
	gdi/gpixmap.cpp \
	gdi/grc.cpp \
	gdi/lcd.cpp \
	gdi/picexif.cpp \
	gdi/picload.cpp \
	gdi/pixmapcache.cpp \
	gdi/region.cpp

gdiincludedir = $(pkgincludedir)/lib/gdi
gdiinclude_HEADERS = \
	gdi/ganimation.h \
	gdi/accel.h \
	gdi/compositing.h \
	gdi/drawing.h \
	gdi/epng.h \
	gdi/epoint.h \
	gdi/erect.h \
	gdi/esize.h \
	gdi/fb.h \
	gdi/font.h \
	gdi/gfont.h \
	gdi/glcddc.h \
	gdi/gpixmap.h \
	gdi/grc.h \
	gdi/lcd.h \
	gdi/picexif.h \
	gdi/picload.h \
	gdi/pixmapcache.h \
	gdi/region.h

if ENABLE_GLES_SHADERS
gdi_libenigma_gdi_a_SOURCES += \
	gdi/egl/gegl_context.cpp \
	gdi/egl/gegl_context.h \
	gdi/egl/gegl_presenter.cpp \
	gdi/egl/gegl_presenter.h \
	gdi/egl/gegl_fallback_presenter.cpp \
	gdi/egl/gegl_fallback_presenter.h \
	gdi/egl/ganimationstyles.cpp \
	gdi/egl/ganimationstyles.h \
	gdi/egl/ganimationeffects.cpp \
	gdi/egl/ganimationeffects.h \
	gdi/egl/gselectionmotion.cpp \
	gdi/egl/gselectionmotion.h \
	gdi/egl/gselectiongesture.cpp \
	gdi/egl/gselectiongesture.h \
	gdi/egl/gegl_dc.cpp \
	gdi/egl/gegl_dc.h \
	gdi/egl/gegl_trial_channel.cpp \
	gdi/egl/gegl_trial_channel.h \
	gdi/egl/gegl_framebuffer_handover.cpp \
	gdi/egl/gegl_framebuffer_handover.h \
	gdi/egl/gframebuffer_copy.cpp \
	gdi/egl/gframebuffer_copy.h \
	gdi/egl/inative_window_provider.h \
	gdi/egl/gles_version.cpp \
	gdi/egl/gles_version.h \
	gdi/egl/gegl_renderer.cpp \
	gdi/egl/gegl_renderer.h \
	gdi/egl/gscene_readback.h \
	gdi/egl/gtexture_cache.cpp \
	gdi/egl/gtexture_cache.h \
	gdi/egl/gtexture_upload.cpp \
	gdi/egl/gtexture_upload.h \
	gdi/egl/shader/gshader.cpp \
	gdi/egl/shader/gshader.h \
	gdi/egl/shader/gtext_shader.cpp \
	gdi/egl/shader/gtext_shader.h \
	gdi/egl/shader/gadvanced_shader.cpp \
	gdi/egl/shader/gadvanced_shader.h \
	gdi/egl/shader/gglyph_lut_shader.cpp \
	gdi/egl/shader/gglyph_lut_shader.h \
	gdi/egl/shader/gtexture_shader.cpp \
	gdi/egl/shader/gtexture_shader.h \
	gdi/egl/shader/guniform_cache.h
endif

if ENABLE_VUPLUS_EGL_PROVIDER
gdi_libenigma_gdi_a_SOURCES += \
	gdi/egl/platform/vuplus/vuplus_window_provider.cpp \
	gdi/egl/platform/vuplus/vuplus_window_provider.h \
	gdi/egl/platform/vuplus/vuplus_nxpl_abi.h
endif

if ENABLE_VUPL_EGL_PROVIDER
gdi_libenigma_gdi_a_SOURCES += \
	gdi/egl/platform/vuplus/vupl_window_provider.cpp \
	gdi/egl/platform/vuplus/vupl_window_provider.h
endif

if HAVE_LIBSDL
gdi_libenigma_gdi_a_SOURCES += gdi/sdl.cpp
gdiinclude_HEADERS += gdi/sdl.h
else
gdi_libenigma_gdi_a_SOURCES += gdi/gfbdc.cpp
gdiinclude_HEADERS += gdi/gfbdc.h
endif

if LCD_FRAMEBUFFER_MODE
gdi_libenigma_gdi_a_SOURCES += \
	gdi/fblcd.cpp \
	gdi/fblcd.h
endif
