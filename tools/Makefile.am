bin_SCRIPTS = enigma2.sh
if ENABLE_GLES_SHADERS
bin_SCRIPTS += egl_trial_supervisor.py
endif
lib_LTLIBRARIES = libopen.la

libopen_la_SOURCES = libopen.c
libopen_la_LIBADD = @LIBDL_LIBS@

EXTRA_DIST = enigma2.sh.in egl_trial_supervisor.py
