installdir = $(pkglibdir)/python/Plugins/SystemPlugins

SUBDIRS = SoftwareManager PositionerSetup Satfinder \
	SatelliteEquipmentControl Videomode VideoTune Hotplug \
	DefaultServicesScanner DiseqcTester CommonInterfaceAssignment \
	CableScan FastScan OSDPositionSetup OSD3DSetup VideoClippingSetup \
	VideoEnhancement WirelessLan NetworkWizard FastChannelChange LCNScanner

if HAVE_LIBVUGLES2
SUBDIRS += AnimationSetup
else
if HAVE_OSDANIMATION
SUBDIRS += AnimationSetup
else
if ENABLE_GLES_SHADERS
SUBDIRS += AnimationSetup
endif
endif
endif

if DM9X0
SUBDIRS += FSBLUpdater
endif

install_PYTHON =	\
	__init__.py
