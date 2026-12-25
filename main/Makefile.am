AM_CPPFLAGS = \
	-I$(top_srcdir) \
	-I$(top_srcdir)/include \
	-include Python.h \
	-include $(top_builddir)/enigma2_config.h

AM_CXXFLAGS = \
	$(LIBSDL_CFLAGS) $(EGL_CFLAGS) $(GLES2_CFLAGS) $(EGL_TEST_X11_CFLAGS)

bin_PROGRAMS = enigma2

enigma2_SOURCES = \
	bsod.cpp \
	bsod.h \
	enigma.cpp \
	version_info.cpp \
	version_info.h \
	version.h

if ENABLE_EXPERIMENTAL_MAIN_EGL
enigma2_SOURCES += egl_trial_start.cpp egl_trial_start.h
MAIN_TRIAL_OBJECT = egl_trial_start.o
MAIN_TRIAL_TEST_CPPFLAGS = -DE2_TEST_APPROVAL_PROVIDED
endif

enigma2_LDADD_WHOLE = \
	$(top_builddir)/lib/actions/libenigma_actions.a \
	$(top_builddir)/lib/base/libenigma_base.a \
	$(top_builddir)/lib/components/libenigma_components.a \
	$(top_builddir)/lib/driver/libenigma_driver.a \
	$(top_builddir)/lib/mmi/libenigma_mmi.a \
	$(top_builddir)/lib/dvb/libenigma_dvb.a \
	$(top_builddir)/lib/dvb_ci/libenigma_dvb_ci.a \
	$(top_builddir)/lib/gdi/libenigma_gdi.a \
	$(top_builddir)/lib/gui/libenigma_gui.a \
	$(top_builddir)/lib/python/libenigma_python.a \
	$(top_builddir)/lib/nav/libenigma_nav.a \
	$(top_builddir)/lib/network/libenigma_network.a \
	$(top_builddir)/lib/service/libenigma_service.a

enigma2_LDADD = \
	@TUXTXT_LIBS@ \
	@BASE_LIBS@ \
	@LIBGIF_LIBS@ \
	@LIBWEBP_LIBS@ \
	@LIBJPEG_LIBS@ \
	@LIBVUGLES2_LIBS@ \
	@LIBSDL_LIBS@ \
	@LIBXINE_LIBS@ \
	@PTHREAD_LIBS@ \
	@PYTHON_LIBS@ \
	@LIBDDVD_LIBS@ \
	@ALSA_LIBS@ \
	@AVAHI_LIBS@ \
	@LIBHIACCEL_LIBS@ \
	@NXPL_LIBS@ \
	@VUPL_LIBS@ \
	@EGL_LIBS@ \
	@GLES2_LIBS@ \
	@LIBDL_LIBS@ \
	@SWSCALE_LIBS@ \
	@LIBATOMIC_LIBS@ \
	-ltuxtxt32bpp

enigma2_LDFLAGS = -Wl,--export-dynamic

if HAVE_GIT_DIR
GIT_DIR = $(top_srcdir)/.git
GIT = git --git-dir=$(GIT_DIR)

if HAVE_FAKE_GIT_DIR
ENIGMA2_COMMIT_DATE = `grep '^CommitDate:' $(GIT_DIR)/last_commit_info | cut -d' ' -f2`
ENIGMA2_BRANCH = `cat $(GIT_DIR)/branch`
else
ENIGMA2_COMMIT_DATE = `$(GIT) log --no-color -n 1 --pretty=format:%cd --date=short`
ENIGMA2_BRANCH = `$(GIT) branch --no-color 2>/dev/null | sed -e '/^[^*]/d' -e 's/* \(.*\)/\1/'`
ENIGMA2_REV = `$(GIT) describe --abbrev=7 --always --long --tags`
endif
endif

BUILT_SOURCES = version-intermediate.h
.INTERMEDIATE: version-intermediate.h
.PHONY: version-intermediate.h
version-intermediate.h:
	$(AM_V_GEN)touch $@
	-$(AM_V_at)[ -n "$(ENIGMA2_COMMIT_DATE)" ] && echo "#define ENIGMA2_COMMIT_DATE \"$(ENIGMA2_COMMIT_DATE)\"" >> $@
	-$(AM_V_at)[ -n "$(ENIGMA2_BRANCH)" ] && echo "#define ENIGMA2_BRANCH \"$(ENIGMA2_BRANCH)\"" >> $@
	-$(AM_V_at)[ -n "$(ENIGMA2_REV)" ] && echo "#define ENIGMA2_REV \"$(ENIGMA2_REV)\"" >> $@
	$(AM_V_at)([ -f version.h ] && diff -q version.h $@ >/dev/null) || $(INSTALL_HEADER) $@ version.h

enigma2$(EXEEXT): $(enigma2_OBJECTS) $(enigma2_DEPENDENCIES) $(enigma2_LDADD_WHOLE)
	$(AM_V_CXXLD)$(CXXLD) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $(enigma2_LDFLAGS) $(enigma2_OBJECTS) \
		-Wl,--whole-archive $(enigma2_LDADD_WHOLE) -Wl,--no-whole-archive $(enigma2_LDADD) $(LIBS)

EXTRA_DIST = test_glyph_dispatch.cpp test_render_thread.cpp test_graphics_abi.cpp test_graphics_abi_host.cpp test_graphics_external_abi.cpp test_graphics_legacy_abi.cpp test_graphics_opcode_abi.cpp test_graphics_init.cpp test_font_atlas.cpp test_gles_shader.cpp test_gles_texture.cpp test_gles_upload.cpp test_gles_cache.cpp test_egl_renderer.cpp test_egl_context.cpp test_egl_presenter.cpp test_egl_native.cpp test_egl_init.cpp test_tuxtxt_wrapper.cpp test_tuxtxt_shims.h test_gfbdc_registration.cpp test_gfbdc_shims.h test_gfbdc_no_gles.cpp test_fb_lock.cpp test_vuplus_provider.cpp test_vupl_provider.cpp test_vupl_include/eglvuplus.h test_fb_fallback.cpp
CLEANFILES = test_glyph_dispatch.o test_render_thread.o test_graphics_abi.o test_graphics_abi_host.o test_graphics_abi_host$(EXEEXT) test_graphics_external_abi.o test_graphics_legacy_abi.so test_graphics_opcode_abi.o test_graphics_init$(EXEEXT) test_font_atlas.o test_gles_shader.o test_gles_texture.o test_gles_upload.o test_gles_cache.o test_egl_renderer.o test_egl_context.o test_egl_presenter.o test_egl_native.o test_egl_init.o test_egl_isolated_init.o test_egl_trial_start.o test_tuxtxt_wrapper.o test_tuxtxt_wrapper_real.o test_gfbdc_registration.o test_gfbdc_real.o test_gfbdc_no_gles.o test_gfbdc_no_gles$(EXEEXT) test_fb_lock$(EXEEXT) test_fb_fallback.o enigma-test.o test_glyph_dispatch$(EXEEXT) test_vuplus_provider$(EXEEXT) test_vupl_provider$(EXEEXT)

if ENABLE_GLES_SHADERS
SHADER_TEST_OBJECTS = test_gles_shader.o test_gles_texture.o test_gles_upload.o test_gles_cache.o test_egl_renderer.o test_egl_context.o test_egl_presenter.o test_fb_fallback.o
SHADER_TEST_ENV = EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1
VUPLUS_PROVIDER_TEST = test_vuplus_provider$(EXEEXT)
endif

if ENABLE_VUPL_EGL_PROVIDER
VUPL_PROVIDER_TEST = test_vupl_provider$(EXEEXT)
endif

if ENABLE_EGL_NATIVE_TESTS
NATIVE_TEST_OBJECTS = test_egl_native.o test_egl_init.o test_egl_isolated_init.o test_egl_trial_start.o test_tuxtxt_wrapper.o test_tuxtxt_wrapper_real.o test_gfbdc_registration.o test_gfbdc_real.o
NATIVE_TEST_LIBS = $(EGL_TEST_X11_LIBS) -Wl,--wrap=pthread_create
GFBDC_TEST_EGL_HEADER = $(top_srcdir)/lib/gdi/egl/gegl_dc.h
GFBDC_AUTO_INIT_TEST_FLAGS = -DE2_TEST_GFBDC_AUTO_INIT \
	-DprepareEGLFramebufferAutoInit=prepareIsolatedEGLFramebufferAutoInit \
	-DgetEGLFramebufferAutoInitSize=getIsolatedEGLFramebufferAutoInitSize \
	-DcreateEGLFramebufferTrialDC=createIsolatedEGLFramebufferTrialDC \
	-DstartEGLFramebufferTrial=startIsolatedEGLFramebufferTrial \
	-DcreateEGLFramebufferDirectDC=createIsolatedEGLFramebufferDirectDC \
	-DstartEGLFramebufferDirect=startIsolatedEGLFramebufferDirect
EINIT_TEST_RENAMES = -DeInit=IsolatedEInit -DeAutoInit=IsolatedEAutoInit \
	-DeAutoInitP0=IsolatedEAutoInitP0 -DeAutoInitP1=IsolatedEAutoInitP1 \
	-DeAutoInitPtr=IsolatedEAutoInitPtr

test_egl_init.o: $(top_srcdir)/main/test_egl_init.cpp $(top_srcdir)/lib/gdi/accel.h
	$(AM_V_CXX)$(CXX) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(EINIT_TEST_RENAMES) -c -o $@ $<

test_egl_isolated_init.o: $(top_srcdir)/lib/base/init.cpp
	$(AM_V_CXX)$(CXX) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(EINIT_TEST_RENAMES) -c -o $@ $<

test_egl_trial_start.o: $(top_srcdir)/main/egl_trial_start.cpp $(top_srcdir)/main/egl_trial_start.h
	$(AM_V_CXX)$(CXX) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(EINIT_TEST_RENAMES) $(GFBDC_AUTO_INIT_TEST_FLAGS) \
		$(MAIN_TRIAL_TEST_CPPFLAGS) -DinitializeEGLTrialGraphics=initializeIsolatedEGLTrialGraphics \
		-DinitializeEGLDirectGraphics=initializeIsolatedEGLDirectGraphics -c -o $@ $<

test_egl_native.o: $(top_srcdir)/main/test_egl_native.cpp \
	$(top_srcdir)/lib/gdi/accel.h $(top_srcdir)/lib/gdi/gfbdc.h $(top_srcdir)/lib/gdi/egl/gegl_dc.h \
	$(top_srcdir)/lib/gdi/egl/gegl_trial_channel.h

test_tuxtxt_wrapper.o: $(top_srcdir)/main/test_tuxtxt_wrapper.cpp \
	$(top_srcdir)/main/test_tuxtxt_shims.h $(top_srcdir)/lib/components/tuxtxtapp.h

test_tuxtxt_wrapper_real.o: $(top_srcdir)/lib/components/tuxtxtapp.cpp \
	$(top_srcdir)/main/test_tuxtxt_shims.h $(top_srcdir)/lib/components/tuxtxtapp.h \
	$(top_srcdir)/lib/gdi/egl/gegl_dc.h
	$(AM_V_CXX)$(CXX) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) -include $(top_srcdir)/main/test_tuxtxt_shims.h \
		-DeTuxtxtApp=IsolatedTuxtxtApp -Dinit_eTuxtxtApp=init_isolated_tuxtxt \
		-Dtuxtxt_run_ui=test_tuxtxt_run_ui -Dtuxtxt_init=test_tuxtxt_init \
		-Dtuxtxt_start=test_tuxtxt_start -Dtuxtxt_stop=test_tuxtxt_stop \
		-Dtuxtxt_close=test_tuxtxt_close -Dtuxtxt_handlePressedKey=test_tuxtxt_handlePressedKey \
		-c -o $@ $<
endif

test_gfbdc_registration.o: $(top_srcdir)/main/test_gfbdc_registration.cpp \
	$(top_srcdir)/main/test_gfbdc_shims.h $(GFBDC_TEST_EGL_HEADER)

if ENABLE_GLES_SHADERS
test_glyph_dispatch.o: $(top_srcdir)/main/test_glyph_dispatch.cpp \
	$(top_srcdir)/lib/gdi/egl/gegl_trial_channel.h

test_render_thread.o: $(top_srcdir)/main/test_render_thread.cpp \
	$(top_srcdir)/lib/gdi/egl/gegl_trial_channel.h
endif

test_gfbdc_real.o: $(top_srcdir)/lib/gdi/gfbdc.cpp $(top_srcdir)/lib/gdi/gfbdc.h $(top_srcdir)/main/test_gfbdc_shims.h $(GFBDC_TEST_EGL_HEADER)
	$(AM_V_CXX)$(CXX) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(GFBDC_AUTO_INIT_TEST_FLAGS) -include $(top_srcdir)/main/test_gfbdc_shims.h \
		-Dinit_gFBDC=init_isolated_gfbdc \
		-DsetAnimation_current=test_setAnimation_current -DsetAnimation_speed=test_setAnimation_speed \
		-DsetAnimation_current_listbox=test_setAnimation_current_listbox \
		-c -o $@ $<

enigma-test.o: enigma.o
	$(AM_V_GEN)objcopy --redefine-sym main=enigma_app_main $< $@

test_graphics_legacy_abi.so: $(top_srcdir)/main/test_graphics_legacy_abi.cpp
	$(AM_V_CXXLD)$(CXXLD) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) -fPIC -shared $(AM_LDFLAGS) $(LDFLAGS) -o $@ $<

test_glyph_dispatch$(EXEEXT): test_glyph_dispatch.o test_render_thread.o test_graphics_abi.o test_graphics_external_abi.o test_graphics_legacy_abi.so test_font_atlas.o $(SHADER_TEST_OBJECTS) $(NATIVE_TEST_OBJECTS) $(MAIN_TRIAL_OBJECT) enigma-test.o bsod.o version_info.o $(enigma2_LDADD_WHOLE)
	$(AM_V_CXXLD)$(CXXLD) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $(enigma2_LDFLAGS) \
		test_glyph_dispatch.o test_render_thread.o test_graphics_abi.o test_graphics_external_abi.o test_font_atlas.o $(SHADER_TEST_OBJECTS) $(NATIVE_TEST_OBJECTS) $(MAIN_TRIAL_OBJECT) enigma-test.o bsod.o version_info.o \
		-Wl,--whole-archive $(enigma2_LDADD_WHOLE) -Wl,--no-whole-archive $(enigma2_LDADD) $(NATIVE_TEST_LIBS) $(LIBS)

test_gfbdc_no_gles$(EXEEXT): test_gfbdc_no_gles.o test_gfbdc_registration.o test_gfbdc_real.o $(MAIN_TRIAL_OBJECT) enigma-test.o bsod.o version_info.o $(enigma2_LDADD_WHOLE)
	$(AM_V_CXXLD)$(CXXLD) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $(enigma2_LDFLAGS) \
		test_gfbdc_no_gles.o test_gfbdc_registration.o test_gfbdc_real.o $(MAIN_TRIAL_OBJECT) enigma-test.o bsod.o version_info.o \
		-Wl,--whole-archive $(enigma2_LDADD_WHOLE) -Wl,--no-whole-archive $(enigma2_LDADD) $(LIBS)

test_graphics_abi_host$(EXEEXT): test_graphics_abi_host.o test_graphics_abi.o test_graphics_legacy_abi.so
	$(AM_V_CXXLD)$(CXXLD) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $(enigma2_LDFLAGS) test_graphics_abi_host.o test_graphics_abi.o $(LIBDL_LIBS)

test_graphics_init$(EXEEXT): $(top_srcdir)/main/test_graphics_init.cpp $(top_srcdir)/lib/base/init.cpp
	$(AM_V_CXXLD)$(CXXLD) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $^

test_fb_lock$(EXEEXT): $(top_srcdir)/main/test_fb_lock.cpp $(top_srcdir)/lib/gdi/fb.cpp
	$(AM_V_CXXLD)$(CXXLD) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $^ \
		-Wl,--wrap=open -Wl,--wrap=open64 -Wl,--wrap=close -Wl,--wrap=ioctl \
		-Wl,--wrap=mmap -Wl,--wrap=mmap64 -Wl,--wrap=msync -Wl,--wrap=munmap @PTHREAD_LIBS@

test_vuplus_provider$(EXEEXT): $(top_srcdir)/main/test_vuplus_provider.cpp $(top_srcdir)/lib/gdi/egl/platform/vuplus/vuplus_window_provider.cpp
	$(AM_V_CXXLD)$(CXXLD) $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $^

test_vupl_provider$(EXEEXT): $(top_srcdir)/main/test_vupl_provider.cpp $(top_srcdir)/lib/gdi/egl/platform/vuplus/vupl_window_provider.cpp
	$(AM_V_CXXLD)$(CXXLD) -I$(top_srcdir)/main/test_vupl_include $(AM_CPPFLAGS) $(CPPFLAGS) $(AM_CXXFLAGS) $(CXXFLAGS) $(AM_LDFLAGS) $(LDFLAGS) -o $@ $^

check-local: test_glyph_dispatch$(EXEEXT) test_graphics_abi_host$(EXEEXT) test_graphics_init$(EXEEXT) test_graphics_opcode_abi.o $(VUPLUS_PROVIDER_TEST) $(VUPL_PROVIDER_TEST)
	./test_graphics_abi_host$(EXEEXT) ./test_graphics_legacy_abi.so
	./test_graphics_init$(EXEEXT)
	$(SHADER_TEST_ENV) timeout 30s ./test_glyph_dispatch$(EXEEXT) "$(top_srcdir)/data/fonts/DejaVuSans.ttf"
if ENABLE_GLES_SHADERS
	./test_vuplus_provider$(EXEEXT)
endif
if ENABLE_VUPL_EGL_PROVIDER
	./test_vupl_provider$(EXEEXT)
endif
