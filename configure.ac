AC_INIT([enigma2],[7],[norhap.telegram])
AM_INIT_AUTOMAKE([dist-bzip2 no-define tar-pax -Wno-portability])
AC_CONFIG_HEADERS([enigma2_config.h])

# Silent rules are available since 1.11, but older versions
# are still in use. So don't use them unconditionally.
m4_ifdef([AM_SILENT_RULES], [AM_SILENT_RULES([yes])])

AC_USE_SYSTEM_EXTENSIONS
AC_SYS_LARGEFILE

AC_PROG_CC
AC_PROG_CXX
m4_ifdef([LT_INIT], [LT_INIT], [AC_PROG_LIBTOOL])
AC_CONFIG_MACRO_DIR([m4])
AC_OPENMP()

AC_PATH_PROG(MSGFMT, msgfmt, AC_MSG_ERROR(Could not find msgfmt))

AM_PATH_PYTHON
AX_PYTHON_DEVEL
AX_PKG_SWIG
AX_SWIG_ENABLE_CXX
AX_SWIG_PYTHON
AX_PTHREAD

TUXBOX_APPS_DVB

AM_CONDITIONAL(HAVE_GIT_DIR, test -d "$srcdir/.git")
AM_CONDITIONAL(HAVE_FAKE_GIT_DIR, test -f "$srcdir/.git/last_commit_info")

dnl versions of gstreamer and plugins-base
AC_ARG_WITH(gstversion,
	AS_HELP_STRING([--with-gstversion],[use gstreamer version (major.minor)]),
	[GST_MAJORMINOR=$withval],[GST_MAJORMINOR=0.10])

PKG_CHECK_MODULES(TUXTXT, tuxbox-tuxtxt)
PKG_CHECK_MODULES(GSTREAMER, gstreamer-$GST_MAJORMINOR gstreamer-pbutils-$GST_MAJORMINOR gstreamer-video-$GST_MAJORMINOR)
PKG_CHECK_MODULES(BASE, [freetype2 fribidi >= 1.0.0 harfbuzz >= 0.9.38 gstreamer-$GST_MAJORMINOR gstreamer-pbutils-$GST_MAJORMINOR gstreamer-video-$GST_MAJORMINOR glib-2.0 gio-2.0 libdvbsi++ libpng libwebp libxml-2.0 sigc++-3.0 libssl libcrypto libcurl])
AC_MSG_CHECKING([for HarfBuzz FreeType integration])
saved_CPPFLAGS=$CPPFLAGS
saved_LIBS=$LIBS
CPPFLAGS="$CPPFLAGS $BASE_CFLAGS"
LIBS="$BASE_LIBS $LIBS"
AC_LINK_IFELSE([AC_LANG_PROGRAM([[#include <hb-ft.h>]],
	[[hb_face_destroy(hb_ft_face_create_referenced((FT_Face)0));]])],
	[AC_MSG_RESULT([yes])], [AC_MSG_ERROR([HarfBuzz must be built with FreeType support])])
CPPFLAGS=$saved_CPPFLAGS
LIBS=$saved_LIBS
PKG_CHECK_MODULES(LIBDDVD, libdreamdvd, HAVE_LIBDDVD="yes", HAVE_LIBDDVD="no")
AM_CONDITIONAL(HAVE_LIBDDVD, test "$HAVE_LIBDDVD" = "yes")
PKG_CHECK_MODULES(AVAHI, avahi-client)

AC_CHECK_LIB([atomic], [__atomic_exchange_8], [LIBATOMIC_LIBS="-latomic"], [LIBATOMIC_LIBS=""])
AC_SUBST(LIBATOMIC_LIBS)
AC_CHECK_LIB([udfread], [udfread_init])
AC_CHECK_LIB([dl], [dlopen], [LIBDL_LIBS="-ldl"], [AC_MSG_ERROR([Could not find libdl])])
AC_SUBST(LIBDL_LIBS)
AC_CHECK_LIB([jpeg], [jpeg_set_defaults], [LIBJPEG_LIBS="-ljpeg"], [AC_MSG_ERROR([Could not find libjpeg])])
AC_SUBST(LIBJPEG_LIBS)
AC_CHECK_LIB([ungif], [DGifOpen], [LIBGIF_LIBS="-lungif"], [AC_CHECK_LIB([gif], [DGifOpen], [LIBGIF_LIBS="-lgif"], [AC_MSG_ERROR([Could not find libgif or libungif])])])
AC_SUBST(LIBGIF_LIBS)
AC_CHECK_LIB([webp], [WebPDecodeRGB],[LIBWEBP_LIBS="-lwebp"], [AC_MSG_ERROR([Could not find libwebp])])
AC_SUBST(LIBWEBP_LIBS)

PKG_CHECK_MODULES([SWSCALE], [libswscale], [
    AC_DEFINE([HAVE_SWSCALE], [1], [Define if libswscale is available])
], [
    AC_MSG_WARN([Could not find libswscale, scaling support will be disabled.])
])

AC_ARG_WITH(crashlogemail,
	[  --with-crashlogemail=crash log email address],
	[CRASHLOGEMAIL="$withval"],[CRASHLOGEMAIL="norhap@telegram"])
AC_SUBST(CRASHLOGEMAIL)
AC_DEFINE_UNQUOTED(CRASH_EMAILADDR,"$CRASHLOGEMAIL",[crash log email address])

AC_ARG_WITH(boxtype,
	[  --with-boxtype=NAME box type [[none,dm800...]]],
	[MACHINE="$withval"],[MACHINE="dm800"])
AC_SUBST(MACHINE)
AC_DEFINE_UNQUOTED(MACHINE,"$MACHINE",[box type])

AM_CONDITIONAL(DREAMBOX, test `echo "$MACHINE" | cut -b 1-2` == "dm" -o `echo "$MACHINE" | cut -b 1-5` == "dream")
AM_CONDITIONAL(VUSOLO4K, test "$MACHINE" == vusolo4k)
AM_CONDITIONAL(VUUNO4K, test "$MACHINE" == vuuno4k)
AM_CONDITIONAL(VUUNO4KSE, test "$MACHINE" == vuuno4kse)
AM_CONDITIONAL(VUULTIMO4K, test "$MACHINE" == vuultimo4k)
AM_CONDITIONAL(VUDUO4K, test "$MACHINE" == vuduo4k)
AM_CONDITIONAL(VUDUO4KSE, test "$MACHINE" == vuduo4kse)
AM_CONDITIONAL(GB7252, test "$MACHINE" == gbue4k)
AM_CONDITIONAL(GB7252, test "$MACHINE" == gbquad4k)

AS_IF([test "$MACHINE" == "beyonwizt2"],[AC_DEFINE(HWBEYONWIZT2, 1,[beyonwizt2])])
AS_IF([test "$MACHINE" == "dm8000"],[AC_DEFINE(HWDM8000, 1,[dm8000])])
AS_IF([test "$MACHINE" == "dm7020hd" -o "$MACHINE" == "dm7020hdv2"],[AC_DEFINE(HWDM7020HD, 1,[dm7020hd])])
AS_IF([test "$MACHINE" == "dm7080"],[AC_DEFINE(HWDM7080, 1,[dm7080])])
AS_IF([test "$MACHINE" == "dm820"],[AC_DEFINE(HWDM820, 1,[dm820])])
AS_IF([test "$MACHINE" == "dm520" -o "$MACHINE" == "dm525"],[AC_DEFINE(HWDM520, 1,[dm520])])
AS_IF([test "$MACHINE" == "dm900"],[AC_DEFINE(HWDM900, 1,[dm900])])
AS_IF([test "$MACHINE" == "dm920"],[AC_DEFINE(HWDM920, 1,[dm920])])
AS_IF([test "$MACHINE" == "dm800se"],[AC_DEFINE(HWDM800SE, 1,[dm800se])])
AS_IF([test "$MACHINE" == "dm500hd"],[AC_DEFINE(HWDM500HD, 1,[dm500hd])])
AS_IF([test "$MACHINE" == "dm800sev2"],[AC_DEFINE(HWDM800SEV2, 1,[dm800sev2])])
AS_IF([test "$MACHINE" == "dm500hdv2"],[AC_DEFINE(HWDM500HDV2, 1,[dm500hdv2])])
AS_IF([test "$MACHINE" == "dual"],[AC_DEFINE(HWDUAL, 1,[dual4k])])
AS_IF([test "$MACHINE" == "et7x00"],[AC_DEFINE(HWET7X00, 1,[et7x00])])
AS_IF([test "$MACHINE" == "gbip4k"],[AC_DEFINE(HWGBIP4K, 1,[gbip4k])])
AS_IF([test "$MACHINE" == "gbquad4k"],[AC_DEFINE(HWGBQUAD4K, 1,[gbquad4k])])
AS_IF([test "$MACHINE" == "gbquad4kpro"],[AC_DEFINE(HWGBQUAD4KPRO, 1,[gbquad4kpro])])
AS_IF([test "$MACHINE" == "gbtrio4k"],[AC_DEFINE(HWGBTRIO4K, 1,[gbtrio4k])])
AS_IF([test "$MACHINE" == "gbtrio4kpro"],[AC_DEFINE(HWGBTRIO4KPRO, 1,[gbtrio4kpro])])
AS_IF([test "$MACHINE" == "gbue4k"],[AC_DEFINE(HWGBUE4K, 1,[gbue4k])])
AS_IF([test "$MACHINE" == "h7"],[AC_DEFINE(HWH7, 1,[h7])])
AS_IF([test "$MACHINE" == "h9"],[AC_DEFINE(HWH9, 1,[h9])])
AS_IF([test "$MACHINE" == "h9combo"],[AC_DEFINE(HWH9COMBO, 1,[h9combo])])
AS_IF([test "$MACHINE" == "h9combose"],[AC_DEFINE(HWH9COMBOSE, 1,[h9combose])])
AS_IF([test "$MACHINE" == "h9se"],[AC_DEFINE(HWH9SE, 1,[h9se])])
AS_IF([test "$MACHINE" == "h10"],[AC_DEFINE(HWH10, 1,[h10])])
AS_IF([test "$MACHINE" == "h11"],[AC_DEFINE(HWH11, 1,[h11])])
AS_IF([test "$MACHINE" == "h17"],[AC_DEFINE(HWH17, 1,[h17])])
AS_IF([test "$MACHINE" == "hd51"],[AC_DEFINE(HWHD51, 1,[hd51])])
AS_IF([test "$MACHINE" == "hd61"],[AC_DEFINE(HWHD61, 1,[hd61])])
AS_IF([test "$MACHINE" == "multiboxpro"],[AC_DEFINE(HWMULTIBOXPRO, 1,[multiboxpro])])
AS_IF([test "$MACHINE" == "osnino"],[AC_DEFINE(HWOSNINO, 1,[osnino])])
AS_IF([test "$MACHINE" == "osmio4k"],[AC_DEFINE(HWOSMIO4K, 1,[osmio4k])])
AS_IF([test "$MACHINE" == "osmio4kplus"],[AC_DEFINE(HWOSMIO4KPLUS, 1,[osmio4Kplus])])
AS_IF([test "$MACHINE" == "pulse4k"],[AC_DEFINE(HWPULSE4K, 1,[pulse4k])])
AS_IF([test "$MACHINE" == "pulse4kmini"],[AC_DEFINE(HWPULSE4KMINI, 1,[pulse4kmini])])
AS_IF([test "$MACHINE" == "sf8008m"],[AC_DEFINE(HWSF8008M, 1,[sf8008m])])
AS_IF([test "$MACHINE" == "sf8008"],[AC_DEFINE(HWSF8008, 1,[sf8008])])
AS_IF([test "$MACHINE" == "sfx6008"],[AC_DEFINE(HWSFX6008, 1,[sfx6008])])
AS_IF([test "$MACHINE" == "sx988"],[AC_DEFINE(HWSX988, 1,[sx988])])
AS_IF([test "$MACHINE" == "sx88v2"],[AC_DEFINE(HWSX88V2, 1,[sx88v2])])
AS_IF([test "$MACHINE" == "u5"],[AC_DEFINE(HWU5, 1,[u5])])
AS_IF([test "$MACHINE" == "ustym4kpro"],[AC_DEFINE(HWUSTYM4KPRO, 1,[ustym4kpro])])
AS_IF([test "$MACHINE" == "vuduo2"],[AC_DEFINE(HWVUDUO2, 1,[vuduo2])])
AS_IF([test "$MACHINE" == "vuduo4k"],[AC_DEFINE(HWVUDUO4K, 1,[vuduo4k])])
AS_IF([test "$MACHINE" == "vuduo4kse"],[AC_DEFINE(HWVUDUO4KSE, 1,[vuduo4kse])])
AS_IF([test "$MACHINE" == "vusolo2"],[AC_DEFINE(HWVUSOLO2, 1,[vusolo2])])
AS_IF([test "$MACHINE" == "vusolo4k"],[AC_DEFINE(HWVUSOLO4K, 1,[vusolo4k])])
AS_IF([test "$MACHINE" == "vusolose"],[AC_DEFINE(HWVUSOLOSE, 1,[vusolose])])
AS_IF([test "$MACHINE" == "vuultimo"],[AC_DEFINE(HWVUULTIMO, 1,[vuultimo])])
AS_IF([test "$MACHINE" == "vuultimo4k"],[AC_DEFINE(HWVUULTIMO4K, 1,[vuultimo4k])])
AS_IF([test "$MACHINE" == "vuuno4k"],[AC_DEFINE(HWVUUNO4K, 1,[vuuno4k])])
AS_IF([test "$MACHINE" == "vuuno4kse"],[AC_DEFINE(HWVUUNO4KSE, 1,[vuuno4kse])])
AS_IF([test "$MACHINE" == "vuzero"],[AC_DEFINE(HWVUZERO, 1,[vuzero])])
AS_IF([test "$MACHINE" == "vuzero4k"],[AC_DEFINE(HWVUZERO4K, 1,[vuzero4k])])

AC_ARG_WITH(brandname,
	[  --with-brandname=NAME brand name [[none,dreambox...]]],
	[MACHINE_BRAND="$withval"],[MACHINE_BRAND="dreambox"])
AC_SUBST(MACHINE_BRAND)
AC_DEFINE_UNQUOTED(MACHINE_BRAND,"$MACHINE_BRAND",[brand name])

AC_ARG_WITH(platform,
	AS_HELP_STRING([--with-platform],[build for PLATFORM, $withval]),
	[PLATFORM="$withval"],[PLATFORM=""])
AC_SUBST(PLATFORM)
AC_DEFINE_UNQUOTED(PLATFORM,"$PLATFORM",[platform])

AC_ARG_WITH(e2rev,
	AS_HELP_STRING([--with-e2rev],[value of E2REV, $withval]),
	[E2REV="$withval"],[E2REV=""])
AC_SUBST(E2REV)
AC_DEFINE_UNQUOTED(E2REV,"$E2REV",[enigma2 revision])

AC_ARG_WITH(nolcd,
	AS_HELP_STRING([--with-nolcd], [disable ascii based lcd, yes or no]),
	[[withnolcd=$withval]],
	[[withnolcd=no]]
)
if test x"$withnolcd" != xno ; then
	AC_DEFINE(NO_LCD, 1,[Define when disable an ascii based lcd device])
fi
AM_CONDITIONAL(NO_LCD, test x"$withnolcd" != xno)

AC_ARG_WITH(textlcd,
	AS_HELP_STRING([--with-textlcd], [use ascii based lcd, yes or no]),
	[[withtextlcd=$withval]],
	[[withtextlcd=no]]
)
if test x"$withtextlcd" != xno ; then
	AC_DEFINE(HAVE_TEXTLCD, 1,[Define when using an ascii based lcd device])
fi
AM_CONDITIONAL(HAVE_TEXTLCD, test x"$withtextlcd" != xno)

AC_ARG_WITH(7segment,
	AS_HELP_STRING([--with-7segment], [use ascii based lcd, yes or no]),
	[[with7segment=$withval]],
	[[with7segment=no]]
)
if test x"$with7segment" != xno ; then
	AC_DEFINE(HAVE_7SEGMENT, 1,[Define when using an ascii based lcd device])
fi
AM_CONDITIONAL(HAVE_7SEGMENT, test x"$with7segment" != xno)

AC_ARG_WITH(colorlcd220,
	AS_HELP_STRING([--with-colorlcd220], [use 220x176 16bpp color display, yes or no]),
	[[withcolorlcd220=$withval]],
	[[withcolorlcd220=no]]
)
if test x"$withcolorlcd220" != xno ; then
	AC_DEFINE(HAVE_COLORLCD220, 1,[Define when using a 220x176 color display device])
fi
AM_CONDITIONAL(HAVE_COLORLCD220, test x"$withcolorlcd220" != xno)

AC_ARG_WITH(colorlcd240,
	AS_HELP_STRING([--with-colorlcd240], [use 240x320 16bpp color display, yes or no]),
	[[withcolorlcd240=$withval]],
	[[withcolorlcd240=no]]
)
if test x"$withcolorlcd240" != xno ; then
	AC_DEFINE(HAVE_COLORLCD240, 1,[Define when using a 240x320 color display device])
fi
AM_CONDITIONAL(HAVE_COLORLCD240, test x"$withcolorlcd240" != xno)

AC_ARG_WITH(colorlcd390,
	AS_HELP_STRING([--with-colorlcd390], [use 390x240 16bpp color display, yes or no]),
	[[withcolorlcd390=$withval]],
	[[withcolorlcd390=no]]
)
if test x"$withcolorlcd390" != xno ; then
	AC_DEFINE(HAVE_COLORLCD390, 1,[Define when using a 390x240 color display device])
fi
AM_CONDITIONAL(HAVE_COLORLCD390, test x"$withcolorlcd390" != xno)

AC_ARG_WITH(colorlcd400,
	AS_HELP_STRING([--with-colorlcd400], [use 400x176 16bpp color display, yes or no]),
	[[withcolorlcd400=$withval]],
	[[withcolorlcd400=no]]
)
if test x"$withcolorlcd400" != xno ; then
	AC_DEFINE(HAVE_COLORLCD400, 1,[Define when using a 400x176 color display device])
fi
AM_CONDITIONAL(HAVE_COLORLCD400, test x"$withcolorlcd400" != xno)

AC_ARG_WITH(colorlcd480,
	AS_HELP_STRING([--with-colorlcd480], [use 480x320 16bpp color display, yes or no]),
	[[withcolorlcd480=$withval]],
	[[withcolorlcd480=no]]
)
if test x"$withcolorlcd480" != xno ; then
	AC_DEFINE(HAVE_COLORLCD480, 1,[Define when using a 480x320 color display device])
fi
AM_CONDITIONAL(HAVE_COLORLCD480, test x"$withcolorlcd480" != xno)

AC_ARG_WITH(colorlcd720,
	AS_HELP_STRING([--with-colorlcd720], [use 720x576 16bpp color display, yes or no]),
	[[withcolorlcd720=$withval]],
	[[withcolorlcd720=no]]
)
if test x"$withcolorlcd720" != xno ; then
	AC_DEFINE(HAVE_COLORLCD720, 1,[Define when using a 720x576 color display device])
fi
AM_CONDITIONAL(HAVE_COLORLCD720, test x"$withcolorlcd720" != xno)

AC_ARG_WITH(colorlcd800,
	AS_HELP_STRING([--with-colorlcd800], [use 800x480 16bpp color display, yes or no]),
	[[withcolorlcd800=$withval]],
	[[withcolorlcd800=no]]
)
if test x"$withcolorlcd800" != xno ; then
	AC_DEFINE(HAVE_COLORLCD800, 1,[Define when using a 800x480 color display device])
fi
AM_CONDITIONAL(HAVE_COLORLCD800, test x"$withcolorlcd800" != xno)

AC_ARG_WITH(bwlcd128,
	AS_HELP_STRING([--with-bwlcd128], [use 128x32 1bpp black and white display, yes or no]),
	[[withbwlcd128=$withval]],
	[[withbwlcd128=no]]
)
if test x"$withbwlcd128" != xno ; then
	AC_DEFINE(HAVE_BWLCD128, 1,[Define when using a 128x32 black and white display device])
fi
AM_CONDITIONAL(HAVE_BWLCD128, test x"$withbwlcd128" != xno)

AC_ARG_WITH(bwlcd140,
	AS_HELP_STRING([--with-bwlcd140], [use 140x32 1bpp black and white display, yes or no]),
	[[withbwlcd140=$withval]],
	[[withbwlcd140=no]]
)
if test x"$withbwlcd140" != xno ; then
	AC_DEFINE(HAVE_BWLCD140, 1,[Define when using a 140x32 black and white display device])
fi
AM_CONDITIONAL(HAVE_BWLCD140, test x"$withbwlcd140" != xno)

AC_ARG_WITH(bwlcd255,
	AS_HELP_STRING([--with-bwlcd255], [use 255x64 1bpp black and white display, yes or no]),
	[[withbwlcd255=$withval]],
	[[withbwlcd255=no]]
)
if test x"$withbwlcd255" != xno ; then
	AC_DEFINE(HAVE_BWLCD255, 1,[Define when using a 255x64 black and white display device])
fi
AM_CONDITIONAL(HAVE_BWLCD255, test x"$withbwlcd255" != xno)

AC_ARG_WITH(libsdl,
	AS_HELP_STRING([--with-libsdl],[use libsdl, yes or no]),
	[with_libsdl=$withval],[with_libsdl=no])
if test "$with_libsdl" = "yes"; then
	PKG_CHECK_MODULES(LIBSDL, sdl)
fi
AM_CONDITIONAL(HAVE_LIBSDL, test "$with_libsdl" = "yes")

AC_ARG_WITH(libxine,
	AS_HELP_STRING([--with-libxine],[use libxine, yes or no]),
	[with_libxine=$withval],[with_libxine=no])
if test "$with_libxine" = "yes"; then
	PKG_CHECK_MODULES(LIBXINE, libxine)
	AC_DEFINE([WITH_XINE],[1],[Define to 1 if you have libxine])
fi
AM_CONDITIONAL(HAVE_LIBXINE, test "$with_libxine" = "yes")

AC_ARG_WITH(debug,
	AS_HELP_STRING([--without-debug],[disable debugging code]),
	[with_debug="$withval"],[with_debug="yes"])
if test "$with_debug" = "yes"; then
	AC_DEFINE([DEBUG],[1],[Define to 1 to enable debugging code])
fi

AC_ARG_WITH(memcheck,
	AS_HELP_STRING([--with-memcheck],[enable memory leak checks]),
	[with_memcheck="$withval"],[with_memcheck="no"])
if test "$with_memcheck" = "yes"; then
	AC_DEFINE([MEMLEAK_CHECK],[1],[Define to 1 to enable memory leak checks])
fi

AC_ARG_WITH(po,
	AS_HELP_STRING([--with-po],[enable updating of po files]),
	[with_po="$withval"],[with_po="no"])
if test "$with_po" = "yes"; then
	AC_PATH_PROG(MSGINIT, msginit)
	AC_PATH_PROG(MSGMERGE, msgmerge)
	AC_PATH_PROG(MSGUNIQ, msguniq)
	AC_PATH_PROG(MSGATTRIB, msgattrib)
	AC_PATH_PROG(XGETTEXT, xgettext)
	if test -z "$MSGINIT" -o -z "$MSGMERGE" -o -z "$MSGUNIQ" -o -z "$MSGATTRIB" -o -z "$XGETTEXT"; then
		AC_MSG_ERROR([Could not find required gettext tools])
	fi
fi
AM_CONDITIONAL(UPDATE_PO, test "$with_po" = "yes")

AC_ARG_WITH(alsa,
	AS_HELP_STRING([--with-alsa], [Enable ALSA support]),
	[[with_alsa=$withval]],
	[[with_alsa=no]]
)
if test x"$with_alsa" == xyes ; then
	AC_DEFINE(HAVE_ALSA, 1,[Enables ALSA support])
	PKG_CHECK_MODULES(ALSA, alsa)
fi

AC_ARG_WITH(alsacard,
	AS_HELP_STRING([--with-alsacard=card], [use 'card' for alsa card device, e.g. hw:0]),
	[[with_alsacard=$withval]],
	[[with_alsacard=no]]
)
if test x"$with_alsacard" != xno ; then
	AC_DEFINE_UNQUOTED(ALSA_CARD, "$withval",[Defines which alsa card to use])
fi

AC_ARG_WITH(alsamixer,
	AS_HELP_STRING([--with-alsamixer=mixername], [use alsa 'mixername' for volume control, e.g. Master]),
	[[with_alsamixer=$withval]],
	[[with_alsamixer=no]]
)
if test x"$with_alsamixer" != xno ; then
	AC_DEFINE_UNQUOTED(ALSA_VOLUME_MIXER, "$withval",[Defines which alsa mixer to use for volume control])
fi

AC_ARG_WITH(fbdev,
	AS_HELP_STRING([--with-fbdev=devicename], [use devicename for framebuffer device, e.g. /dev/fb0 ]),
	[[with_fbdev=$withval]],
	[[with_fbdev=no]]
)
if test x"$with_fbdev" != xno ; then
	AC_DEFINE_UNQUOTED(FB_DEV, "$withval", [Defines which device to use for main framebuffer (e.g. /dev/fb0)])
fi

AC_ARG_WITH(lcddev,
	AS_HELP_STRING([--with-lcddev=devicename], [use devicename for lcd framebuffer device, e.g. /dev/fb1 ]),
	[[with_lcddev=$withval]],
	[[with_lcddev=no]]
)
if test x"$with_lcddev" != xno ; then
	AC_DEFINE_UNQUOTED(LCD_DEV, "$withval", [Defines which device to use for lcd (e.g. /dev/fb1)])
fi

AC_ARG_WITH(amlogic,
	AS_HELP_STRING([--with-amlogic], [use amlogic MPEG decoder]),
	[[with_amlogic=$withval]],
	[[with_amlogic=no]]
)

FFMPEG_CFLAGS=" "

AM_CONDITIONAL(DREAMNEXTGEN, test "$MACHINE" == dreamone -o "$MACHINE" == dreamtwo)
if test "$MACHINE" == "dreamone" -o "$MACHINE" == "dreamtwo"; then
	ALSA_CFLAGS="-lasound"
	FFMPEG_CFLAGS=" -lavdevice -lavformat -lavcodec -lswresample -lswscale -lavutil -lm "
	AC_DEFINE(DREAMNEXTGEN, 1, [Dreambox NexT Generation Hardware])
fi

AC_ARG_WITH(fcc,
	AS_HELP_STRING([--with-fcc], [add FCC system plugin]),
	[[with_fcc=$withval]],
	[[with_fcc=no]]
)
AM_CONDITIONAL(HAVE_FCC, test x"$with_fcc" = xyes)
if test x"$with_fcc" = xyes ; then
	AC_DEFINE(HAVE_FCC, 1,[add FCC system plugin])
fi

AC_ARG_WITH(alphablendingacceleration,
	AS_HELP_STRING([--with-alphablendingacceleration=never/always/auto], [alphablending acceleration strategy: never accelerate / always accelerate / automatically decide when to accelerate (default)]),
	[[with_alphablendingacceleration=$withval]],
	[[with_alphablendingacceleration=auto]]
)
if test x"$with_alphablendingacceleration" = xnever ; then
	AC_DEFINE_UNQUOTED(FORCE_NO_BLENDING_ACCELERATION, 1, [Do not attempt to accelerate alphablending blits])
elif test x"$with_alphablendingacceleration" = xalways ; then
	AC_DEFINE_UNQUOTED(FORCE_ALPHABLENDING_ACCELERATION, 1, [Accelerate alphablending blits])
fi

AC_ARG_WITH(accelerationthreshold,
	AS_HELP_STRING([--with-accelerationthreshold=n], [use acceleration threshold of n bytes]),
	[[with_accelerationthreshold=$withval]],
	[[with_accelerationthreshold=48000]]
)
AC_DEFINE_UNQUOTED(GFX_SURFACE_ACCELERATION_THRESHOLD, $with_accelerationthreshold,[Configure threshold for accelerated surfaces (in bytes)])

AC_ARG_WITH(fillaccelerationthreshold,
	AS_HELP_STRING([--with-fillaccelerationthreshold=n], [use fill acceleration threshold of n bytes]),
	[[with_fillaccelerationthreshold=$withval]],
	[[with_fillaccelerationthreshold=80000]]
)
AC_DEFINE_UNQUOTED(GFX_SURFACE_FILL_ACCELERATION_THRESHOLD, $with_fillaccelerationthreshold,[Configure threshold for accelerated fill operations (in bytes)])

AC_ARG_WITH(blitaccelerationthreshold,
	AS_HELP_STRING([--with-blitaccelerationthreshold=n], [use blit acceleration threshold of n bytes]),
	[[with_blitaccelerationthreshold=$withval]],
	[[with_blitaccelerationthreshold=0]]
)
AC_DEFINE_UNQUOTED(GFX_SURFACE_BLIT_ACCELERATION_THRESHOLD, $with_blitaccelerationthreshold,[Configure threshold for accelerated blit operations (in bytes)])

AC_ARG_WITH(accelerationaccumulation,
	AS_HELP_STRING([--with-accelerationaccumulation], [accumulate blit/fill acceleration operations]),
	[[with_accelerationaccumulation=$withval]],
	[[with_accelerationaccumulation=no]]
)
if test x"$with_accelerationaccumulation" = xyes ; then
	AC_DEFINE(SUPPORT_ACCUMULATED_ACCELERATION_OPERATIONS, 1,[Accumulate blit/fill acceleration operations])
fi

AC_ARG_ENABLE([gles-shaders],
	AS_HELP_STRING([--enable-gles-shaders], [build experimental GLES shaders and off-screen renderer (does not select EGL output)]),
	[enable_gles_shaders="$enableval"], [enable_gles_shaders=no])
AS_CASE([$enable_gles_shaders], [yes|no], [], [AC_MSG_ERROR([--enable-gles-shaders accepts yes or no])])
AS_IF([test "x$enable_gles_shaders" = "xyes"], [
	PKG_CHECK_MODULES([GLES2], [glesv2], [], [
		AC_MSG_NOTICE([glesv2.pc not found; testing -lGLESv2 directly])
		GLES2_CFLAGS=""
		GLES2_LIBS="-lGLESv2"
	])
	PKG_CHECK_MODULES([EGL], [egl], [], [
		AC_MSG_NOTICE([egl.pc not found; testing -lEGL directly])
		EGL_CFLAGS=""
		EGL_LIBS="-lEGL"
	])
	saved_CPPFLAGS="$CPPFLAGS"
	saved_LIBS="$LIBS"
	CPPFLAGS="$CPPFLAGS $GLES2_CFLAGS $EGL_CFLAGS"
	LIBS="$GLES2_LIBS $EGL_LIBS $LIBS"
	AC_LANG_PUSH([C++])
	AC_MSG_CHECKING([whether EGL and GLES2 headers and libraries link])
	AC_LINK_IFELSE([AC_LANG_PROGRAM([[
		#include <EGL/egl.h>
		#include <GLES2/gl2.h>
	]], [[
		eglGetDisplay(EGL_DEFAULT_DISPLAY);
		glGetError();
	]])], [AC_MSG_RESULT([yes])], [AC_MSG_FAILURE([EGL or GLES2 development headers or libraries are missing or incomplete])])
	AC_LANG_POP([C++])
	CPPFLAGS="$saved_CPPFLAGS"
	LIBS="$saved_LIBS"
	AC_DEFINE([ENABLE_GLES_SHADERS], [1], [Build experimental GLES shaders])
])
AM_CONDITIONAL([ENABLE_GLES_SHADERS], [test "x$enable_gles_shaders" = "xyes"])

AC_ARG_ENABLE([vuplus-egl-provider],
	AS_HELP_STRING([--enable-vuplus-egl-provider], [build the experimental Vu+ NXPL window provider]),
	[enable_vuplus_egl_provider="$enableval"], [enable_vuplus_egl_provider=no])
AS_CASE([$enable_vuplus_egl_provider], [yes|no], [], [AC_MSG_ERROR([--enable-vuplus-egl-provider accepts yes or no])])
AS_IF([test "x$enable_vuplus_egl_provider" = "xyes"], [
	AS_IF([test "x$enable_gles_shaders" != "xyes"], [AC_MSG_ERROR([--enable-vuplus-egl-provider requires --enable-gles-shaders])])
	AS_IF([test -z "$NXPL_LIBS"], [
		PKG_CHECK_MODULES([NXPL], [nxpl], [], [
			AC_MSG_NOTICE([nxpl.pc not found; testing Vu+ libraries directly])
			NXPL_LIBS="-lnxpl -ldvb_client -ldvb_base"
		])
	])
	saved_CPPFLAGS="$CPPFLAGS"
	saved_LIBS="$LIBS"
	CPPFLAGS="$CPPFLAGS $NXPL_CFLAGS -I$srcdir"
	LIBS="$NXPL_LIBS $EGL_LIBS $LIBS"
	AC_LANG_PUSH([C++])
	AC_MSG_CHECKING([whether Vu+ NXPL and Nexus client symbols link])
	AC_LINK_IFELSE([AC_LANG_PROGRAM([[
		#include <lib/gdi/egl/platform/vuplus/vuplus_nxpl_abi.h>
	]], [[
		NXPL_PlatformHandle handle = 0;
		NXPL_NativeWindowInfoEXT info;
		NxClient_Join(0);
		NXPL_RegisterNexusDisplayPlatform(&handle, 0);
		NXPL_GetDefaultNativeWindowInfoEXT(&info);
		void *window = NXPL_CreateNativeWindowEXT(&info);
		NXPL_DestroyNativeWindow(window);
		NXPL_UnregisterNexusDisplayPlatform(handle);
		NxClient_Uninit();
	]])], [AC_MSG_RESULT([yes])], [AC_MSG_FAILURE([Vu+ NXPL or Nexus client libraries are missing or incomplete; set NXPL_CFLAGS and NXPL_LIBS if needed])])
	AC_LANG_POP([C++])
	CPPFLAGS="$saved_CPPFLAGS"
	LIBS="$saved_LIBS"
])
AM_CONDITIONAL([ENABLE_VUPLUS_EGL_PROVIDER], [test "x$enable_vuplus_egl_provider" = "xyes"])

AC_ARG_ENABLE([experimental-main-egl],
	AS_HELP_STRING([--enable-experimental-main-egl], [compile the guarded experimental Vu+ main EGL entry (not hardware-ready)]),
	[enable_experimental_main_egl="$enableval"], [enable_experimental_main_egl=no])
AS_CASE([$enable_experimental_main_egl], [yes|no], [], [AC_MSG_ERROR([--enable-experimental-main-egl accepts yes or no])])
AS_IF([test "x$enable_experimental_main_egl" = "xyes"], [
	AS_IF([test "x$enable_vuplus_egl_provider" != "xyes"], [AC_MSG_ERROR([--enable-experimental-main-egl requires --enable-vuplus-egl-provider])])
	AS_IF([test "x$with_libsdl" = "xyes"], [AC_MSG_ERROR([--enable-experimental-main-egl requires --with-libsdl=no])])
	AC_DEFINE([ENABLE_EXPERIMENTAL_MAIN_EGL], [1], [Compile experimental guarded main EGL entry])
])
AM_CONDITIONAL([ENABLE_EXPERIMENTAL_MAIN_EGL], [test "x$enable_experimental_main_egl" = "xyes"])

AC_ARG_ENABLE([vupl-egl-provider],
	AS_HELP_STRING([--enable-vupl-egl-provider], [build the experimental libvupl window provider]),
	[enable_vupl_egl_provider="$enableval"], [enable_vupl_egl_provider=no])
AS_CASE([$enable_vupl_egl_provider], [yes|no], [], [AC_MSG_ERROR([--enable-vupl-egl-provider accepts yes or no])])
AS_IF([test "x$enable_vupl_egl_provider" = "xyes"], [
	AS_IF([test "x$enable_gles_shaders" != "xyes"], [AC_MSG_ERROR([--enable-vupl-egl-provider requires --enable-gles-shaders])])
	AS_IF([test -z "$VUPL_LIBS"], [
		saved_VUPL_CFLAGS="$VUPL_CFLAGS"
		PKG_CHECK_MODULES([VUPL], [libvupl], [], [
			AC_MSG_NOTICE([libvupl.pc unavailable or incomplete; testing -lvupl directly])
			VUPL_CFLAGS="$saved_VUPL_CFLAGS"
			VUPL_LIBS="-lvupl"
		])
		VUPL_LIBS="$VUPL_LIBS -Wl,--no-as-needed -lnxpl $EGL_LIBS -Wl,--as-needed"
	])
	saved_CPPFLAGS="$CPPFLAGS"
	saved_LIBS="$LIBS"
	CPPFLAGS="$CPPFLAGS $VUPL_CFLAGS"
	LIBS="$VUPL_LIBS $LIBS"
	AC_LANG_PUSH([C++])
	AC_MSG_CHECKING([whether the Vu+ libvupl window API links])
	AC_LINK_IFELSE([AC_LANG_PROGRAM([[
		#include <eglvuplus.h>
	]], [[
		float aspect = 1.0f;
		VUGLES_InitPlatformAndDefaultDisplay("enigma2", &aspect, 1920, 1080);
		VUGLES_PlatformHandle platform = 0;
		VUGLES_RegisterDisplayPlatform(&platform);
		VUGLES_NativeWindowInfo info;
		VUGLES_GetDefaultNativeWindowInfo(&info);
		void *window = VUGLES_CreateNativeWindow(&info);
		VUGLES_DestroyNativeWindow(window);
	]])], [AC_MSG_RESULT([yes])], [AC_MSG_FAILURE([Vu+ libvupl, NXPL or EGL headers or libraries are missing or incomplete])])
	AC_LANG_POP([C++])
	CPPFLAGS="$saved_CPPFLAGS"
	LIBS="$saved_LIBS"
])
AM_CONDITIONAL([ENABLE_VUPL_EGL_PROVIDER], [test "x$enable_vupl_egl_provider" = "xyes"])

AC_ARG_ENABLE([egl-native-tests],
	AS_HELP_STRING([--enable-egl-native-tests], [build experimental X11 EGL window tests]),
	[enable_egl_native_tests="$enableval"], [enable_egl_native_tests=no])
AS_CASE([$enable_egl_native_tests], [yes|no], [], [AC_MSG_ERROR([--enable-egl-native-tests accepts yes or no])])
AS_IF([test "x$enable_egl_native_tests" = "xyes"], [
	AS_IF([test "x$enable_gles_shaders" != "xyes"], [AC_MSG_ERROR([--enable-egl-native-tests requires --enable-gles-shaders])])
	PKG_CHECK_MODULES([EGL_TEST_X11], [x11])
	AC_DEFINE([ENABLE_EGL_NATIVE_TESTS], [1], [Build experimental X11 EGL window tests])
])
AM_CONDITIONAL([ENABLE_EGL_NATIVE_TESTS], [test "x$enable_egl_native_tests" = "xyes"])

AC_ARG_WITH(libvugles2,
	AS_HELP_STRING([--with-libvugles2],[use libvugles2, yes or no]),
	[with_libvugles2=$withval],[with_libvugles2=no])
if test "$with_libvugles2" = "yes"; then
	PKG_CHECK_MODULES(LIBVUGLES2, [libvugles2])
	GLES_CFLAGS="-DUSE_LIBVUGLES2"
fi
AM_CONDITIONAL(HAVE_LIBVUGLES2, test "$with_libvugles2" = "yes")

AC_ARG_WITH(libhiaccel,
	AS_HELP_STRING([--with-libhiaccel],[use libhiaccel, yes or no]),
	[with_libhiaccel=$withval],[with_libhiaccel=no])
if test "$with_libhiaccel" = "yes"; then
	PKG_CHECK_MODULES(LIBHIACCEL, [libhiaccel])
	HIACCEL_CFLAGS="-DUSE_LIBHIACCEL"
fi
if test x"$with_libhiaccel" != xno ; then
	AC_DEFINE(HAVE_HISILICON_ACCEL, 1,[define add HISILICON ACCEL])
fi

AC_ARG_WITH(osdanimation,
	AS_HELP_STRING([--with-osdanimation], [use osd animation, yes or no]),
	[[withosdanimation=$withval]],
	[[withosdanimation=no]]
)
if test x"$withosdanimation" != xno ; then
	AC_DEFINE(HAVE_OSDANIMATION, 1,[Define if driver supports animation of osd])
fi
AM_CONDITIONAL(HAVE_OSDANIMATION, test x"$withosdanimation" != xno)

AC_ARG_WITH(subttxtabnormalptsdiffs,
	AS_HELP_STRING([--with-subttxtabnormalptsdiffs=n], [use n/90 msec diffs for subtitle and teletext abnormal pts]),
	[[with_subttxtabnormalptsdiffs=$withval]],
	[[with_subttxtabnormalptsdiffs=1800000]]
)
AC_DEFINE_UNQUOTED(SUBT_TXT_ABNORMAL_PTS_DIFFS, $with_subttxtabnormalptsdiffs,[Configure abnormal pts for subtitle and teletext])

AM_CONDITIONAL(DM9X0, test `echo "$MACHINE" | cut -b 1-3` == "dm9")
AM_CONDITIONAL(DREAMBOXDMM2, test "$PLATFORM" == "dm4kgen" -o "$PLATFORM" == "dm3gen" -o "$PLATFORM" == "dm2gen")

AM_CONDITIONAL(HAVE_COLORLCD1, test "$MACHINE" == "dm8000" -o "$MACHINE" == "dm800" -o "$MACHINE" == "dm7020hd" -o "$MACHINE" == "dm7020hdv2")
AM_CONDITIONAL(HAVE_COLORLCD2, test "$MACHINE" == "dm800se" -o "$MACHINE" == "dm800sev2" -o "$MACHINE" == "dm820")
AM_CONDITIONAL(HAVE_COLORLCD3, test "$MACHINE" == "dm7080")
AM_CONDITIONAL(HAVE_GRAUTEC70X0, test "$MACHINE" == "dm7020hd" -o "$MACHINE" == "dm7020hdv2" -o "$MACHINE" == "dm7080")
AM_CONDITIONAL(HAVE_GRAUTEC8000, test "$MACHINE" == "dm8000")
AM_CONDITIONAL(LCD_FRAMEBUFFER_MODE, test "$MACHINE" == et8500 -o "$MACHINE" == et8500s -o "$MACHINE" == 8100s)

if test "$MACHINE" == "u41" -o "$MACHINE" == "u42" -o "$MACHINE" == "u43" -o "$MACHINE" == "u45"; then
	AC_DEFINE(USE_VIDEO_MODE_HD, 1,[define use valid Video Modes])
fi

if test "$MACHINE" == "mbmicro" -o "$MACHINE" == "e4hd" -o "$MACHINE" == "e4hdhybrid" -o "$MACHINE" == "twinboxlcd" -o "$MACHINE" == "singleboxlcd" -o "$MACHINE" == "twinboxlcdci5" -o "$MACHINE" == "sf208" -o "$MACHINE" == "sf228" -o "$MACHINE" == "sf238" -o "$MACHINE" == "odin2hybrid" -o "$MACHINE" == "odinplus"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
fi

if test "$MACHINE" == "8100s"; then
	AC_DEFINE(KEY_VIDEO_TO_KEY_BOOKMARKS, 1,[define when rc sends a KEY_VIDEO event for its KEY_BOOKMARKS])
	AC_DEFINE(LCD_FRAMEBUFFER_MODE, 1,[define the framebuffer LCD mode])
fi

if test "$MACHINE" == "blackbox7405"; then
	AC_DEFINE(KEY_PLAY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_MEDIA_TO_KEY_BOOKMARKS, 1,[define when rc sends a KEY_MEDIA event for its KEY_BOOKMARKS key])
	AC_DEFINE(KEY_VIDEO_IS_KEY_SCREEN, 1,[define when rc sends a KEY_VIDEO event for its KEY_SCREEN key])
	AC_DEFINE(KEY_ARCHIVE_TO_KEY_DIRECTORY, 1,[define when rc sends a KEY_MEDIA event for its KEY_BOOKMARKS key])
	AC_DEFINE(KEY_TIME_TO_KEY_SLOW, 1,[define when rc sends a KEY_TOME event for its KEY_SLOW key])
fi

if test "$MACHINE" == "bwidowx" -o "$MACHINE" == "bwidowx2"; then
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
	AC_DEFINE(KEY_ZOOM_TO_KEY_SCREEN, 1,[define when rc sends a KEY_ZOOM event for its KEY_SCREEN key])
	AC_DEFINE(KEY_LAST_TO_KEY_PVR, 1,[define when rc sends a KEY_LAST event for its KEY_PVR key])
fi

if test "$MACHINE" == "sf8008" -o "$MACHINE" == "sf8008m" -o "$MACHINE" == "ustym4kpro" -o "$MACHINE" == "gbtrio4k" -o "$MACHINE" == "gbtrio4kplus" -o "$MACHINE" == "gbip4k" -o "$MACHINE" == "beyonwizv2" -o "$MACHINE" == "viper4k" -o "$MACHINE" == "qviart5" -o "$MACHINE" == "og2ott4k" -o "$MACHINE" == "og2s4k" -o "$MACHINE" == "sfx6008" -o "$MACHINE" == "sx88v2"; then
	AC_DEFINE(HAVE_HISILICON, 1,[define it is a HISILICON chip])
	AC_DEFINE(CONFIG_HISILICON_FB, 1,[define add HISILICON framebuffer blit])
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
	AC_DEFINE(FORCE_NO_ACCELERATION_SCALE, 1,[define when the framebuffer acceleration does not have scale support])
fi

if test "$MACHINE_BRAND" == "dags"; then
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
fi

if test "$MACHINE_BRAND" == "dreambox"; then
	AC_DEFINE(DREAMBOX, 1, [Dreambox hardware])
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
fi

if test "$MACHINE" == "et8500" -o "$MACHINE" == "et8500s"; then
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
	AC_DEFINE(LCD_FRAMEBUFFER_MODE, 1,[define the framebuffer LCD mode])
fi

if test "$MACHINE" == "dm7020hd" -o "$MACHINE" == "dm7020hdv2" -o "$MACHINE" == "dm820" -o "$MACHINE" == "dm800se" -o "$MACHINE" == "dm800sev2"; then
	AC_DEFINE(DREAMBOX_DUAL_TUNER, 1,[define dreambox dual tuner])
fi

if test "$MACHINE" == "dm820" -o "$MACHINE" == "dm520"; then
	AC_DEFINE(CONFIG_ION, 1,[define when we need to use ION allocator])
fi

if test `echo "$MACHINE" | cut -b 1-3` == "dm9"; then
	AC_DEFINE(DREAMBOX_DUAL_TUNER, 1,[define dreambox dual tuner])
	AC_DEFINE(CONFIG_ION, 1,[define when we need to use ION allocator])
	AC_DEFINE(DREAMBOX_MOVE_LCD, 1,[define when we need to move lcd text a bit to the right])
fi

if test "$MACHINE" == "e4hd" -o "$MACHINE" == "e4hdhybrid"; then
	AC_DEFINE(KEY_POWER2_TO_KEY_WWW, 1,[define when rc sends a KEY_POWER2 event for its KEY_WWW key])
	AC_DEFINE(KEY_DIRECTORY_TO_KEY_FILE, 1,[define when rc sends a KEY_DIRECTORY event for its KEY_FILE key])
fi

if test "$MACHINE_BRAND" == "ebox"; then
	AC_DEFINE(KEY_SCREEN_TO_KEY_ANGLE, 1,[define when rc sends a KEY_SCREEN event for its KEY_ANGLE key])
	AC_DEFINE(KEY_TIME_TO_KEY_SLEEP, 1,[define when rc sends a KEY_TIME event for its KEY_SLEEP])
	AC_DEFINE(KEY_MODE_TO_KEY_AUDIO, 1,[define when rc sends a KEY_MODE event for its AV plus])
fi

if test "$MACHINE" == "et10000"; then
	AC_DEFINE(HAVE_BWLCD128, 1,[define when using a 128x32 black and white display device])
fi

if test "$MACHINE" == "et4x00" -o "$MACHINE" == "et5x00" -o "$MACHINE" == "et6x00" -o "$MACHINE" == "et7x00" -o "$MACHINE" == "et9x00" -o "$MACHINE" == "et8000" -o "$MACHINE" == "et8500" -o "$MACHINE" == "et10000"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_F3_TO_KEY_LIST, 1,[define when rc sends a KEY_F3 event for its KEY_LIST key])
fi

if test "$MACHINE" == "et8500"; then
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
	AC_DEFINE(HAVE_COLORLCD720, 1,[define when using a 720x576 color display device])
fi

if test "$MACHINE" == "et1x000" -o "$MACHINE" == "et7x00" -o "$MACHINE" == "ultramini"; then
	AC_DEFINE(KEY_F1_TO_KEY_F2, 1,[define when rc sends a KEY_F1 event for its KEY_F2 key])
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
fi

if test "$MACHINE" == "et13000" -o "$MACHINE" == "beyonwizu4"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_BOOKMARKS_IS_KEY_DIRECTORY, 1,[define when rc sends a KEY_BOOKMARKS but other box use this key for different mapping we remap to KEY_DIRECTORY])
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
fi

if test "$MACHINE" == "enfinity" -o "$MACHINE" == "marvel1" -o "$MACHINE" == "bre2ze"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_MEDIA_TO_KEY_LIST, 1,[define when rc sends a KEY_MEDIA event for its KEY_LIST key])
fi

if test "$MACHINE" == "x2plus"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
fi

if test "$MACHINE" == "dm7080" -o "$MACHINE" == "dm820" -o "$MACHINE" == "dm900" -o "$MACHINE" == "dm920"; then
	AC_DEFINE(CONFIG_ION, 1,[define BOX use ION Allocator])
	AC_DEFINE(HAVE_HDMIIN_DM, 1,[has hdmi in dm])
	AC_DEFINE(LCD_DM900_Y_OFFSET, 4,[define LCD Y offset for dm900 and dm920])
	AC_DEFINE(DREAMBOX_DUAL_TUNER, 1,[define it is dreambox dual tuner present])
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
fi

if test "$BOXTYPE" == "dm900"; then
	AC_DEFINE(DM900, 1, [Dreambox hardware])
fi

if test "$BOXTYPE" == "dm920"; then
	AC_DEFINE(DM920, 1, [Dreambox hardware])
fi

if test "$MACHINE_BRAND" == "formuler" -o "$MACHINE" == "triplex" -o "$MACHINE" == "sf108" -o "$MACHINE" == "ultrabox"; then
	AC_DEFINE(KEY_F3_TO_KEY_LIST, 1,[define when rc sends a KEY_F3 event for its KEY_LIST key])
	AC_DEFINE(KEY_LAST_TO_KEY_BACK, 1,[define when rc sends a KEY_LAST event for its KEY_BACK key])
	AC_DEFINE(KEY_BOOKMARKS_TO_KEY_MEDIA, 1,[define when rc Playlist sends a KEY_BOOKMARKS event for its KEY_MEDIA key])
	AC_DEFINE(KEY_VIDEO_TO_KEY_FAVORITES, 1,[define when rc FAV key sends a KEY_VIDEO event for its KEY_FAVORITES key])
fi

if test "$MACHINE" == "gb800solo" -o "$MACHINE" == "gb800se" -o "$MACHINE" == "gb800ue" -o "$MACHINE" == "gbquad" -o "$MACHINE" == "gb800seplus" -o "$MACHINE" == "gb800ueplus" -o "$MACHINE" == "gbquadplus" -o "$MACHINE" == "gbipbox" -o "$MACHINE" == "gbultrase" -o "$MACHINE" == "gbultraue" -o "$MACHINE" == "gbultraueh" -o "$MACHINE" == "gbx1" -o "$MACHINE" == "gbx2" -o "$MACHINE" == "gbx3" -o "$MACHINE" == "gbx3h"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_GUIDE_TO_KEY_EPG, 1,[define when rc sends a KEY_HELP event for its KEY_EPG key])
	AC_DEFINE(KEY_F2_TO_KEY_F6, 1,[define when rc sends a KEY_F2 event for its KEY_F6 key])
	AC_DEFINE(KEY_SCREEN_TO_KEY_MODE, 1,[define when rc sends a KEY_MODE event for its KEY_ASPECT key])
	AC_DEFINE(KEY_HOME_TO_KEY_UNKNOWN, 1,[define when rc sends a KEY_UNKNOWN event for its KEY_HOME key])
fi

if test "$MACHINE" == "gbquad4k" -o "$MACHINE" == "gbue4k" -o "$MACHINE" == "gbx34k"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_GUIDE_TO_KEY_EPG, 1,[define when rc sends a KEY_HELP event for its KEY_EPG key])
	AC_DEFINE(KEY_F2_TO_KEY_F6, 1,[define when rc sends a KEY_F2 event for its KEY_F6 key])
	AC_DEFINE(KEY_SCREEN_TO_KEY_MODE, 1,[define when rc sends a KEY_MODE event for its KEY_ASPECT key])
	AC_DEFINE(KEY_CONTEXT_MENU_TO_KEY_AUX, 1,[define when rc sends a KEY_CONTEXT_MENU event for its KEY_AUX key])
	AC_DEFINE(VIDEO_MODE_50, 1,[gigablue workaround for wrong videomode proc])
fi

if test "$MACHINE" == "gbquad4k" -o "$MACHINE" == "vuuno4kse"; then
	AC_DEFINE(HAVE_COLORLCD400, 1,[define when using a 400x176 color display device])
fi

if test "$MACHINE" == "gbue4k"; then
	AC_DEFINE(HAVE_COLORLCD220, 1,[define when using a 220x176 color display device])
fi

if test "$MACHINE" == "hd2400" -o "$MACHINE" == "hd11" -o "$MACHINE" == "hd1100" -o "$MACHINE" == "hd1200" -o "$MACHINE" == "hd500c" -o "$MACHINE" == "hd530c" -o "$MACHINE" == "hd1265" -o "$MACHINE" == "hd1500" -o "$MACHINE" == "hd51" -o "$MACHINE" == "hd60" -o "$MACHINE" == "hd61" -o "$MACHINE" == "hd66se" -o "$MACHINE" == "pulse4k" -o "$MACHINE" == "pulse4kmini" -o "$MACHINE" == "hd52" -o "$MACHINE" == "vs1000" -o "$MACHINE" == "vs1500"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_F3_TO_KEY_LIST, 1,[define when rc sends a KEY_F3 event for its KEY_LIST key])
fi

if test "$BOXTYPE" == "pulse4k" -o "$BOXTYPE" == "pulse4kmini" -o "$BOXTYPE" == "hd61"; then
	AC_DEFINE(HAVE_HISILICON, 1,[define add HISILICON chip])
	AC_DEFINE(CONFIG_HISILICON_FB, 1,[define add HISILICON framebuffer blit])
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
fi

if test "$MACHINE" == "hd2400" -o "$MACHINE" == "vuultimo"; then
	AC_DEFINE(HAVE_BWLCD255, 1,[define when using a 255x64 black and white display device])
fi

if test "$MACHINE_BRAND" == "ini"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
	AC_DEFINE(KEY_MEDIA_TO_KEY_OPEN, 1,[define when rc sends a KEY_MEDIA event for its KEY_OPEN key])
	AC_DEFINE(KEY_SEARCH_TO_KEY_WWW, 1,[define when rc sends a KEY_SEARCH event for its KEY_WWW key])
	AC_DEFINE(KEY_OPTION_TO_KEY_PC, 1,[define when rc sends a KEY_OPTION event for its KEY_PC key])
	AC_DEFINE(KEY_ZOOM_TO_KEY_SCREEN, 1,[define when rc sends a KEY_ZOOM event for its KEY_SCREEN key])
	AC_DEFINE(KEY_VIDEO_TO_KEY_MODE, 1,[define when rc sends a KEY_VIDEO event for its KEY_MODE key])
	AC_DEFINE(KEY_BOOKMARKS_TO_KEY_DIRECTORY, 1,[define when rc sends a KEY_BOOKMARKS event for its KEY_DIRECTORY key])
	AC_DEFINE(KEY_LIST_TO_KEY_PVR, 1,[define when rc sends a KEY_LIST event for its KEY_PVR key])
fi

if test "$MACHINE_BRAND" == "ixuss"; then
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
fi

if test `echo "$MACHINE" | cut -b 1-7` == "mbmicro"; then
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
	AC_DEFINE(FORCE_NO_FILL_ACCELERATION, 1,[define when the framebuffer acceleration does not have fill support])
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
fi

if test "$MACHINE" == "axodin"; then
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
	AC_DEFINE(KEY_POWER2_TO_KEY_WWW, 1,[define when rc sends a KEY_POWER2 event for its KEY_WWW key])
	AC_DEFINE(KEY_DIRECTORY_TO_KEY_FILE, 1,[define when rc sends a KEY_DIRECTORY event for its KEY_FILE key])
fi

if test "$MACHINE" == "maram9"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
fi

if test "$MACHINE" == "osnino" -o "$MACHINE" == "osninoplus" -o "$MACHINE" == "osninopro" -o "$MACHINE" == "osmio4k" -o "$MACHINE" == "osmio4kplus" -o "$MACHINE" == "osmini4k"; then
	AC_DEFINE(KEY_MEDIA_TO_KEY_LIST, 1,[define when rc sends a MEDIA event for its LIST])
	AC_DEFINE(KEY_VIDEO_TO_KEY_ANGLE, 1,[define when rc sends a VIDEO event for its ANGLE])
fi

if test "$MACHINE" == "osmio4k" -o "$MACHINE" == "osmio4kplus" -o "$MACHINE" == "osmini4k"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
fi

if test "$MACHINE" == "sf5008"; then
	AC_DEFINE(FORCE_ALPHABLENDING_ACCELERATION, 1,[define when the framebuffer acceleration has alphablending support, but detection slow down all])
	AC_DEFINE(KEY_LIST_TO_KEY_PVR, 1,[define when rc sends a KEY_LIST event for its KEY_PVR key])
fi

if test "$MACHINE" == "sh1" -o "$MACHINE" == "lc"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
fi

if test "$MACHINE" == "tiviarmin"; then
	AC_DEFINE(TIVIARRC, 1,[define use Tiviar RC keymap])
fi

if test "$MACHINE_BRAND" == "dinobot"; then
	AC_DEFINE(HAVE_HISILICON, 1,[define it is a HISILICON chip])
	AC_DEFINE(KEY_F6_TO_KEY_VIDEO, 1,[define when rc VIDEO key sends a KEY_F6 event for its KEY_VIDEO key])
fi

if test "$MACHINE" == "dinobot4kmini" -o "$MACHINE" == "arivatwin" -o "$MACHINE" == "arivacombo"; then
	AC_DEFINE(KEY_F6_TO_KEY_FAVORITES, 1,[define when rc FAV key sends a KEY_F6 event for its KEY_FAVORITES key])
	AC_DEFINE(KEY_CONTEXT_MENU_TO_KEY_BACK, 1,[define when rc MOUSE key sends a KEY_CONTEXT_MENU event for its KEY_BACK key])
	AC_DEFINE(KEY_WWW_TO_KEY_FILE, 1,[define when rc HOME key sends a KEY_WWW event for its KEY_FILE key])
	AC_DEFINE(KEY_HELP_TO_KEY_AUDIO, 1,[define when rc SETTINGS key sends a KEY_HELP event for its KEY_AUDIO key])
	AC_DEFINE(HAVE_HISILICON, 1,[define it is a HISILICON chip])
fi

if test "$MACHINE" == "tyrant" -o "$MACHINE" == "xcombo" -o "$MACHINE" == "enibox" -o "$MACHINE" == "mago" -o "$MACHINE" == "x1plus" -o "$MACHINE" == "sf108"; then
	AC_DEFINE(KEY_PLAY_ACTUALLY_IS_KEY_PLAYPAUSE, 1,[define when rc sends a KEY_PLAY event for its KEY_PLAYPAUSE key])
	AC_DEFINE(KEY_F3_TO_KEY_LIST, 1,[define when rc sends a KEY_F3 event for its KEY_LIST key])
fi

if test "$MACHINE_BRAND" == "Vu+"; then
	AC_DEFINE(FORCE_NO_BLENDING_ACCELERATION, 1,[define when the framebuffer acceleration does not have alphablending support, though the autodetection might indicate that it does])
	AC_DEFINE(FORCE_NO_FILL_ACCELERATION, 1,[define when the framebuffer acceleration does not have fill support])
	AC_DEFINE(KEY_INFO_TO_KEY_EPG, 1,[define when rc sends a KEY_INFO event for its KEY_EPG key])
	AC_DEFINE(KEY_EDIT_TO_KEY_TIME, 1,[define when rc sends a KEY_TIME event for its KEY_EDIT key])
	AC_DEFINE(DESCRAMBLER_VU, 1 ,[define set IOCTRL for FBCTUNER 8-16])
fi

if test "$MACHINE" == "vuduo2"; then
	AC_DEFINE(HAVE_BWLCD140, 1,[define when using a 140x32 black and white display device])
	AC_DEFINE(FORCE_AUTO_INV, 1,[force Inversion auto for vuplus mipsel boxes])
fi

if test "$MACHINE" == "vusolo4k" -o "$MACHINE" == "vuduo4k" -o "$MACHINE" == "vuduo4kse"; then
	AC_DEFINE(HAVE_COLORLCD480, 1,[define when using a 480x320 color display device])
fi

if test "$MACHINE" == "vuultimo4k"; then
	AC_DEFINE(HAVE_COLORLCD800, 1,[define when using a 800x480 color display device])
fi

if test "$MACHINE" == "vuzero" -o "$MACHINE" == "vuuno" -o "$MACHINE" == "vuultimo" -o "$MACHINE" == "vusolose" -o "$MACHINE" == "vusolo2" -o "$MACHINE" == "vusolo" -o "$MACHINE" == "vuduo"; then
	AC_DEFINE(FORCE_AUTO_INV, 1,[force Inversion auto for vuplus mipsel boxes])
fi

if test "$MACHINE" == "sf4008" -o "$MACHINE" == "beyonwizu4"; then
	AC_DEFINE(LCD_SCROLL_HEX, 1,[define LCD scroll values in hex])
fi

if test "$MACHINE_BRAND" == "wetek" -o "$MACHINE" == "x8hp"; then
	AC_DEFINE(KEY_F7_TO_KEY_MENU, 1,[define when rc sends a KEY_F7 event for its KEY_MENU])
	AC_DEFINE(KEY_F1_TO_KEY_MEDIA, 1,[define when rc sends a KEY_F1 event for its KEY_MEDIA])
	AC_DEFINE(KEY_HOME_TO_KEY_INFO, 1,[define when rc sends a KEY_HOME event for its KEY_INFO])
	AC_DEFINE(KEY_BACK_TO_KEY_EXIT, 1,[define when rc sends a KEY_BACK event for its KEY_EXIT])
	AC_DEFINE(KEY_F2_TO_KEY_EPG, 1,[define when rc sends a KEY_F2 event for its KEY_EPG])
	AC_DEFINE(KEY_ENTER_TO_KEY_OK, 1,[define when rc sends a KEY_ENTER event for its KEY_OK])
	AC_DEFINE(WETEKRC, 1, [WeTek remote uses BACKSPACE to toggle extended functions on numeric buttons])
fi

if test "$MACHINE" == "classm" -o "$MACHINE" == "axodin" -o "$MACHINE" == "axodinc" -o "$MACHINE" == "starsatlx" -o "$MACHINE" == "evo" -o "$MACHINE" == "genius" -o "$MACHINE" == "galaxym6"; then
	AC_DEFINE(PROFILE1, 1,[profile1])
elif test "$MACHINE" == "gb800solo" -o "$MACHINE" == "gb800se" -o "$MACHINE" == "gb800seplus" -o "$MACHINE" == "gbultrase"; then
	AC_DEFINE(PROFILE2, 1,[profile2])
elif test "$MACHINE" == "osmini" -o "$MACHINE" == "spycatmini" -o "$MACHINE" == "osminiplus" -o "$MACHINE" == "spycatminiplus"; then
	AC_DEFINE(PROFILE3, 1,[profile3])
elif test "$MACHINE" == "atemionemesis" -o "$MACHINE" == "sezammarvel" -o "$MACHINE" == "xpeedlx3"; then
	AC_DEFINE(PROFILE4, 1,[profile4])
fi

if test "$MACHINE" == "spycat" -o "$MACHINE" == "spycatmini" -o "$MACHINE" == "spycatminiplus" -o "$MACHINE" == "osmini" -o "$MACHINE" == "osminiplus" -o "$MACHINE" == "osmega" -o "$MACHINE" == "spycat4kmini" -o "$MACHINE" == "spycat4k" -o "$MACHINE" == "spycat4kcombo"; then
	AC_DEFINE(KEY_MEDIA_TO_KEY_LIST, 1,[define when rc sends a MEDIA event for its LIST])
fi

AC_CHECK_HEADERS([sys/klog.h])
AC_CHECK_FUNCS([klogctl])

AC_CHECK_HEADERS([shadow.h])
AC_CHECK_LIB([crypt], [crypt], [BASE_LIBS+=" -lcrypt"], [AC_MSG_ERROR([Could not find crypt])])
AC_CHECK_LIB([rt], [clock_gettime], [BASE_LIBS+=" -lrt"], [AC_MSG_ERROR([Could not find rt])])

ENIGMA2_CFLAGS="-fno-rtti -fno-exceptions -rdynamic -funwind-tables"
AC_SUBST(ENIGMA2_CFLAGS)

AX_CXX_COMPILE_STDCXX([20], [ext], [mandatory])
AX_CHECK_COMPILE_FLAG([-Wattribute-alias], [CXXFLAGS="$CXXFLAGS -Wattribute-alias"])
AX_CHECK_COMPILE_FLAG([-Wattribute-alias=1], [CXXFLAGS="$CXXFLAGS -Wattribute-alias=1"])

CPPFLAGS="$CPPFLAGS $PYTHON_CPPFLAGS"
CFLAGS="$CFLAGS -Wall"
CXXFLAGS="$CXXFLAGS -Wall -Wextra \
	-Wformat=2 -Wformat-overflow=2 -Wformat-nonliteral -Wformat-security \
	-Wimplicit-fallthrough=5 -Wduplicated-branches -Wtrampolines \
	-Wdangling-else -Wshift-overflow=2 -Wswitch \
	-Wunused-but-set-parameter -Wunused-const-variable=1 -Wuninitialized \
	-Wstringop-overflow=3 -Woverlength-strings \
	-Wunsafe-loop-optimizations -Wpointer-arith \
	-Wfloat-equal -Wno-logical-op \
	-Wno-error=maybe-uninitialized -Wno-error=sign-compare \
	-Wno-error=cast-align=strict -Wno-error=ignored-qualifiers \
	-Wno-error=cast-function-type -Wno-error=deprecated-declarations \
	-Wno-error=stringop-truncation -Wno-error=shadow -Wno-error=cast-qual \
	-Wno-error=aggregate-return -Wno-error=missing-field-initializers \
	-Wno-error=packed -Wno-error=vla -Wno-error=clobbered -Wno-error=unused-parameter \
	$BASE_CFLAGS $ENIGMA2_CFLAGS $PTHREAD_CFLAGS $OPENMP_CFLAGS $ALSA_CFLAGS"

CXXFLAGS="$CXXFLAGS -Wall -Wno-psabi \
 	-Wformat=2 -Wformat-overflow=2 -Wformat-nonliteral -Wformat-security \
 	-Wimplicit-fallthrough=5 -Wdangling-else -Wno-error=stringop-truncation \
 	$BASE_CFLAGS $ENIGMA2_CFLAGS $PTHREAD_CFLAGS $OPENMP_CFLAGS $GLES_CFLAGS $ALSA_CFLAGS $FFMPEG_CFLAGS"

AX_SWIG_PYTHON_OPT="$AX_SWIG_PYTHON_OPT -DSWIG_PYTHON_LEGACY_BOOL"

AC_CONFIG_FILES([
Makefile
data/Makefile
data/fonts/Makefile
data/countries/Makefile
data/display/Makefile
data/display/7segment/Makefile
data/display/display/Makefile
data/display/display96/Makefile
data/display/display128/Makefile
data/display/display128dm/Makefile
data/display/display220/Makefile
data/display/display240/Makefile
data/display/display390/Makefile
data/display/display400/Makefile
data/display/display480/Makefile
data/display/display720/Makefile
data/display/display800/Makefile
data/display/displaytext/Makefile
data/display/grautec70x0/Makefile
data/display/grautec70x0/fonts/Makefile
data/display/grautec8000/Makefile
data/display/grautec8000/fonts/Makefile
data/display/vfd128/Makefile
data/display/vfd140/Makefile
data/display/vfd255/Makefile
data/extensions/Makefile
data/keymaps/Makefile
data/hw_info/Makefile
data/rc_models/Makefile
data/skin_default/Makefile
data/skin_default/ratings/Makefile
data/skin_default/window/Makefile
data/skin_default/icons/Makefile
data/skin_default/buttons/Makefile
data/skin_default/epg/Makefile
data/skin_default/spinner/Makefile
data/skin_default/LCDIcons/Makefile
data/skin_fallback_1080/Makefile
data/skin_fallback_1080/buttons/Makefile
data/skin_fallback_1080/epg/Makefile
data/skin_fallback_1080/icons/Makefile
include/Makefile
lib/Makefile
lib/base/eenv.cpp
lib/python/Makefile
lib/python/Components/Makefile
lib/python/Components/Addons/Makefile
lib/python/Components/Converter/Makefile
lib/python/Components/Renderer/Makefile
lib/python/Components/Sources/Makefile
lib/python/Screens/Makefile
lib/python/Plugins/Makefile
lib/python/Plugins/SystemPlugins/AnimationSetup/Makefile
lib/python/Plugins/SystemPlugins/CableScan/Makefile
lib/python/Plugins/SystemPlugins/FastChannelChange/Makefile
lib/python/Plugins/SystemPlugins/FastChannelChange/meta/Makefile
lib/python/Plugins/SystemPlugins/FastScan/Makefile
lib/python/Plugins/SystemPlugins/OSDPositionSetup/Makefile
lib/python/Plugins/SystemPlugins/OSD3DSetup/Makefile
lib/python/Plugins/SystemPlugins/VideoClippingSetup/Makefile
lib/python/Plugins/Extensions/CutListEditor/Makefile
lib/python/Plugins/Extensions/CutListEditor/meta/Makefile
lib/python/Plugins/Extensions/DVDBurn/Makefile
lib/python/Plugins/Extensions/DVDBurn/meta/Makefile
lib/python/Plugins/Extensions/DVDPlayer/Makefile
lib/python/Plugins/Extensions/DVDPlayer/meta/Makefile
lib/python/Plugins/Extensions/EnigmaWeather/Makefile
lib/python/Plugins/Extensions/EnigmaWeather/meta/Makefile
lib/python/Plugins/Extensions/GraphMultiEPG/Makefile
lib/python/Plugins/Extensions/GraphMultiEPG/meta/Makefile
lib/python/Plugins/Extensions/Makefile
lib/python/Plugins/Extensions/MediaPlayer/Makefile
lib/python/Plugins/Extensions/MediaPlayer/meta/Makefile
lib/python/Plugins/Extensions/MediaScanner/Makefile
lib/python/Plugins/Extensions/MediaScanner/meta/Makefile
lib/python/Plugins/Extensions/MiniTV/Makefile
lib/python/Plugins/Extensions/PicturePlayer/Makefile
lib/python/Plugins/Extensions/PicturePlayer/meta/Makefile
lib/python/Plugins/Extensions/PicturePlayer/data/Makefile
lib/python/Plugins/Extensions/SocketMMI/Makefile
lib/python/Plugins/Extensions/SocketMMI/meta/Makefile
lib/python/Plugins/Extensions/SocketMMI/src/Makefile
lib/python/Plugins/Extensions/QuadPip/Makefile
lib/python/Plugins/SystemPlugins/CommonInterfaceAssignment/Makefile
lib/python/Plugins/SystemPlugins/CommonInterfaceAssignment/meta/Makefile
lib/python/Plugins/SystemPlugins/DefaultServicesScanner/Makefile
lib/python/Plugins/SystemPlugins/DefaultServicesScanner/meta/Makefile
lib/python/Plugins/SystemPlugins/DiseqcTester/Makefile
lib/python/Plugins/SystemPlugins/DiseqcTester/meta/Makefile
lib/python/Plugins/SystemPlugins/FSBLUpdater/Makefile
lib/python/Plugins/SystemPlugins/Hotplug/Makefile
lib/python/Plugins/SystemPlugins/Hotplug/meta/Makefile
lib/python/Plugins/SystemPlugins/Makefile
lib/python/Plugins/SystemPlugins/LCNScanner/Makefile
lib/python/Plugins/SystemPlugins/NetworkWizard/Makefile
lib/python/Plugins/SystemPlugins/NetworkWizard/meta/Makefile
lib/python/Plugins/SystemPlugins/PositionerSetup/Makefile
lib/python/Plugins/SystemPlugins/PositionerSetup/meta/Makefile
lib/python/Plugins/SystemPlugins/SatelliteEquipmentControl/Makefile
lib/python/Plugins/SystemPlugins/SatelliteEquipmentControl/meta/Makefile
lib/python/Plugins/SystemPlugins/Satfinder/Makefile
lib/python/Plugins/SystemPlugins/Satfinder/meta/Makefile
lib/python/Plugins/SystemPlugins/SoftwareManager/Makefile
lib/python/Plugins/SystemPlugins/SoftwareManager/meta/Makefile
lib/python/Plugins/SystemPlugins/TempFanControl/Makefile
lib/python/Plugins/SystemPlugins/TempFanControl/meta/Makefile
lib/python/Plugins/SystemPlugins/VideoEnhancement/Makefile
lib/python/Plugins/SystemPlugins/VideoEnhancement/meta/Makefile
lib/python/Plugins/SystemPlugins/VideoTune/Makefile
lib/python/Plugins/SystemPlugins/VideoTune/meta/Makefile
lib/python/Plugins/SystemPlugins/Videomode/Makefile
lib/python/Plugins/SystemPlugins/Videomode/meta/Makefile
lib/python/Plugins/SystemPlugins/WirelessLan/Makefile
lib/python/Plugins/SystemPlugins/WirelessLan/meta/Makefile
lib/python/Tools/Makefile
po/Makefile
main/Makefile
tools/Makefile
tools/enigma2.sh
hotplug/Makefile
enigma2.pc
])
AC_OUTPUT
