from enigma import eConsoleAppContainer, eDVBResourceManager, eGetEnigmaDebugLvl, eLabel, eTimer, getDesktop, getE2Rev, getEnigmaBranch, ePoint, eSize
try:
	from enigma import getGraphicsInfo
except ImportError:
	getGraphicsInfo = None
	print("[About] Graphics information unavailable: enigma does not expose getGraphicsInfo; update the native Enigma2 and Python bindings together.")
from os import listdir, remove
from os.path import getmtime, isfile, join
from glob import glob
from locale import format_string
from requests import exceptions, get
from PIL import Image
from twisted.internet.threads import deferToThread
import skin
from skin import parameters
from Screens.HelpMenu import HelpableScreen
from Screens.Screen import Screen
from Screens.MessageBox import MessageBox
from Components.config import config
from Components.ActionMap import ActionMap, HelpableActionMap
from Components.Sources.StaticText import StaticText
from Components.Harddisk import harddiskmanager
from Components.NimManager import nimmanager
from Components.About import about
from Components.ScrollLabel import ScrollLabel
from Components.Button import Button
from Components.Label import Label
from Components.ProgressBar import ProgressBar
from Components.Console import Console
from Components.GUIComponent import GUIComponent
from Components.Pixmap import MultiPixmap, Pixmap
from Components.Network import iNetwork
from Components.SystemInfo import BoxInfo, SystemInfo, BRAND, MODEL, DISPLAYMODEL
from Tools.Directories import SCOPE_PLUGINS, resolveFilename, fileExists, fileHas, pathExists, fileReadLines, isPluginInstalled
from Tools.Geolocation import geolocation
from Tools.StbHardware import getFPVersion, getProcInfoTypeTuner
from Tools.LoadPixmap import LoadPixmap

MODULE_NAME = __name__.split(".")[-1]

INFO_COLORS = ["N", "H", "P", "V", "M"]
INFO_COLOR = {
	"B": None,
	"N": 0x00ffffff,  # Normal.
	"H": 0x00ffffff,  # Headings.
	"S": 0x00ffffff,  # Subheadings.
	"P": 0x00cccccc,  # Prompts.
	"V": 0x00cccccc,  # Values.
	"M": 0x00ffff00,  # Messages.
	"F": 0x0000ffff  # Features.
}


def getTypeTuner():
	typetuner = {
		"00": _("OTT Model"),
		"10": _("Single"),
		"11": _("Twin"),
		"12": _("Combo"),
		"21": _("Twin Hybrid"),
		"22": _("Single Hybrid")
	}
	if getProcInfoTypeTuner():
		return "%s - %s" % (getProcInfoTypeTuner(), typetuner.get(getProcInfoTypeTuner()))


def getPublicNetworkInformation():
	data = geolocation.getGeolocationData(fields="isp,org,mobile,proxy,query", useCache=True)
	address = data.get("query")
	if not address:
		try:
			address = get("http://api.ipify.org?format=json/", timeout=(3, 2)).content.decode()
		except (exceptions.RequestException, UnicodeDecodeError) as err:
			print("[About] Unable to retrieve public IPv4 address: %s" % err)
	return data, address


class InformationBase(Screen, HelpableScreen):
	def __init__(self, session):
		Screen.__init__(self, session, mandatoryWidgets=["information"])
		HelpableScreen.__init__(self)
		self.skinName = ["Information"]
		self["information"] = ScrollLabel()
		self["key_red"] = StaticText(_("Close"))
		self["key_green"] = StaticText(_("Refresh"))
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["actions"] = HelpableActionMap(self, ["CancelSaveActions", "OkActions", "NavigationActions"], {
			"cancel": (self.keyCancel, _("Close the screen")),
			"close": (self.closeRecursive, _("Close the screen and exit all menus")),
			"save": (self.refreshInformation, _("Refresh the screen")),
			"ok": (self.refreshInformation, _("Refresh the screen")),
			"top": (self["information"].moveTop, _("Move to first line / screen")),
			"pageUp": (self["information"].pageUp, _("Move up a screen")),
			"up": (self["information"].pageUp, _("Move up a screen")),
			"down": (self["information"].pageDown, _("Move down a screen")),
			"pageDown": (self["information"].pageDown, _("Move down a screen")),
			"bottom": (self["information"].moveBottom, _("Move to last line / screen")),
			"right": self.displayInformation,
			"left": self.displayInformation,
		}, prio=0, description=_("Common Information Actions"))
		if isfile(resolveFilename(SCOPE_PLUGINS, join("boxes", "%s.png" % (MODEL)))):
			self["key_info"] = StaticText(_("INFO"))
			self["infoActions"] = HelpableActionMap(self, ["InfoActions"], {
				"info": (self.showReceiverImage, _("Show receiver image(s)"))
			}, prio=0, description=_("Receiver Information Actions"))
		colors = parameters.get("InformationColors", (0x00ffffff, 0x00ffffff, 0x00888888, 0x00888888, 0x00ffff00))
		if len(colors) == len(INFO_COLORS):
			for index in range(len(colors)):
				INFO_COLOR[INFO_COLORS[index]] = colors[index]
		else:
			print("[Information] Warning: %d colors are defined in the skin when %d were expected!" % (len(colors), len(INFO_COLORS)))
		self["information"].setText(_("Loading information, please wait..."))
		self.onInformationUpdated = [self.displayInformation]
		self.onLayoutFinish.append(self.displayInformation)
		self.console = Console()
		self.informationTimer = eTimer()
		self.informationTimer.callback.append(self.fetchInformation)
		self.informationTimer.start(25)

	def showReceiverImage(self):
		self.session.openWithCallback(self.informationWindowClosed, InformationImage)

	def keyCancel(self):
		self.console.killAll()
		self.close()

	def closeRecursive(self):
		self.console.killAll()
		self.close(True)

	def informationWindowClosed(self, *retVal):
		if retVal and retVal[0]:
			self.close(True)

	def fetchInformation(self):
		self.informationTimer.stop()
		for callback in self.onInformationUpdated:
			callback()

	def refreshInformation(self):
		self.informationTimer.start(25)
		for callback in self.onInformationUpdated:
			callback()

	def displayInformation(self):
		pass


class InformationImage(Screen, HelpableScreen):
	skin = """
	<screen name="InformationImage" title="Receiver Image" position="center,center" size="950,560">
		<widget name="name" position="10,10" size="e-20,25" font="Regular;20" horizontalAlignment="center" transparent="1" verticalAlignment="center" />
		<widget name="image" position="10,45" size="e-20,e-105" alphaTest="blend" scale="1" transparent="1" />
		<widget source="key_red" render="Label" position="10,e-50" size="180,40" backgroundColor="key_red" conditional="key_red" font="Regular;20" foregroundColor="key_text" horizontalAlignment="center" verticalAlignment="center">
			<convert type="ConditionalShowHide" />
		</widget>
		<widget source="key_green" render="Label" position="200,e-50" size="180,40" backgroundColor="key_green" conditional="key_green" font="Regular;20" foregroundColor="key_text" horizontalAlignment="center" verticalAlignment="center">
			<convert type="ConditionalShowHide" />
		</widget>
		<widget source="key_yellow" render="Label" position="390,e-50" size="180,40" backgroundColor="key_yellow" conditional="key_yellow" font="Regular;20" foregroundColor="key_text" horizontalAlignment="center" verticalAlignment="center">
			<convert type="ConditionalShowHide" />
		</widget>
		<widget source="key_help" render="Label" position="e-90,e-50" size="80,40" backgroundColor="key_back" conditional="key_help" font="Regular;20" foregroundColor="key_text" horizontalAlignment="center" verticalAlignment="center">
			<convert type="ConditionalShowHide" />
		</widget>
		<widget source="lab1" render="Label" position="0,0" size="0,0" conditional="lab1" font="Regular;22" transparent="1" />
		<widget source="lab2" render="Label" position="0,0" size="0,0" conditional="lab2" font="Regular;18" transparent="1" />
		<widget source="lab3" render="Label" position="0,0" size="0,0" conditional="lab3" font="Regular;18" transparent="1" />
		<widget source="lab4" render="Label" position="0,0" size="0,0" conditional="lab4" font="Regular;18" transparent="1" />
		<widget source="lab5" render="Label" position="0,0" size="0,0" conditional="lab5" font="Regular;18" transparent="1" />
		<widget source="lab6" render="Label" position="0,0" size="0,0" conditional="lab6" font="Regular;18" transparent="1" />
	</screen>"""

	def __init__(self, session):
		Screen.__init__(self, session, mandatoryWidgets=["name", "image"])
		HelpableScreen.__init__(self)
		self["name"] = Label()
		self["image"] = Pixmap()
		self["key_red"] = StaticText(_("Close"))
		self["key_green"] = StaticText(_("Prev Image"))
		self["key_yellow"] = StaticText(_("Next Image"))
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		boxes = "Extensions/OpenWebif/public/images/boxes/"
		remotes = "Extensions/OpenWebif/public/images/remotes/"
		self["actions"] = HelpableActionMap(self, ["OkCancelActions", "ColorActions"], {
			"cancel": (self.keyCancel, _("Close the screen")),
			"close": (self.closeRecursive, _("Close the screen and exit all menus")),
			"ok": (self.nextImage, _("Show next image")),
			"red": (self.keyCancel, _("Close the screen")),
			"green": (self.prevImage, _("Show previous image")),
			"yellow": (self.nextImage, _("Show next image"))
		}, prio=0, description=_("Receiver Image Actions"))
		self.images = (
			(_("Front"), "%s%s.png", (boxes, MODEL)),
			(_("Rear"), "%s%s-rear.png", (boxes, MODEL)),
			(_("Remote Control"), "%s%s.png", (remotes, BoxInfo.getItem("rcname"))),
			(_("Flashing"), "%s%s-flashing.png", (boxes, MODEL)),
			(_("Internal"), "%s%s-internal.png", (boxes, MODEL))
		)
		self.imageIndex = 0
		self.widgetContext = None
		self.onLayoutFinish.append(self.layoutFinished)

	def keyCancel(self):
		self.close()

	def closeRecursive(self):
		self.close(True)

	def prevImage(self):
		self.imageIndex -= 1
		if self.imageIndex < 0:
			self.imageIndex = len(self.images) - 1
		while not isfile(resolveFilename(SCOPE_PLUGINS, self.images[self.imageIndex][1] % self.images[self.imageIndex][2])):
			self.imageIndex -= 1
			if self.imageIndex < 0:
				self.imageIndex = len(self.images) - 1
				break
		self.layoutFinished()

	def nextImage(self):
		self.imageIndex += 1
		while not isfile(resolveFilename(SCOPE_PLUGINS, self.images[self.imageIndex][1] % self.images[self.imageIndex][2])):
			self.imageIndex += 1
			if self.imageIndex >= len(self.images):
				self.imageIndex = 0
				break
		self.layoutFinished()

	def layoutFinished(self):
		if self.widgetContext is None:
			self.widgetContext = tuple(self["image"].getPosition() + self["image"].getSize())
			print(self.widgetContext)
		self["name"].setText("%s  -  %s %s" % (self.images[self.imageIndex][0], BRAND, DISPLAYMODEL))
		imagePath = resolveFilename(SCOPE_PLUGINS, self.images[self.imageIndex][1] % self.images[self.imageIndex][2])
		image = LoadPixmap(imagePath)
		if image:
			img = Image.open(imagePath)
			imageWidth, imageHeight = img.size
			scale = float(self.widgetContext[2]) / imageWidth if imageWidth >= imageHeight else float(self.widgetContext[3]) / imageHeight
			sizeW = int(imageWidth * scale)
			sizeH = int(imageHeight * scale)
			posX = self.widgetContext[0] + int(self.widgetContext[2] / 2.0 - sizeW / 2.0)
			posY = self.widgetContext[1] + int(self.widgetContext[3] / 2.0 - sizeH / 2.0)
			self["image"].instance.move(ePoint(posX, posY))
			self["image"].instance.resize(eSize(sizeW, sizeH))
			self["image"].instance.setPixmap(image)


def formatLine(style, left, right=None):
	styleLen = len(style)
	leftStartColor = "" if styleLen > 0 and style[0] == "B" else r"\c%08x" % (INFO_COLOR.get(style[0], "P") if styleLen > 0 else INFO_COLOR["P"])
	leftEndColor = "" if leftStartColor == "" else r"\c%08x" % INFO_COLOR["N"]
	leftIndent = "    " * int(style[1]) if styleLen > 1 and style[1].isdigit() else ""
	rightStartColor = "" if styleLen > 2 and style[2] == "B" else r"\c%08x" % (INFO_COLOR.get(style[2], "V") if styleLen > 2 else INFO_COLOR["V"])
	rightEndColor = "" if rightStartColor == "" else r"\c%08x" % INFO_COLOR["N"]
	rightIndent = "    " * int(style[3]) if styleLen > 3 and style[3].isdigit() else ""
	if right is None:
		colon = "" if styleLen > 0 and style[0] in ("M", "P", "V") else ""
		return "%s%s%s%s%s" % (leftIndent, leftStartColor, left, colon, leftEndColor)
	return "%s%s%s:%s|%s%s%s%s" % (leftIndent, leftStartColor, left, leftEndColor, rightIndent, rightStartColor, right, rightEndColor)


def graphicsInformation(info):
	if info.get("backend") != "e2egl":
		return ""
	lines = [_("Graphics backend: %s") % "e2egl / GLES"]
	for key, label in (
		("egl_version", _("EGL version: %s")),
		("gles_version", _("GLES version: %s")),
		("vendor", _("Graphics vendor: %s")),
		("renderer", _("Graphics renderer: %s"))
	):
		if info.get(key):
			lines.append(label % info[key])
	width, height = info.get("surface_width"), info.get("surface_height")
	if width and height:
		lines.append(_("Graphics surface: %s") % ("%sx%s" % (width, height)))
	return "\n".join(lines) + "\n"


class About(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.setTitle(_("About"))
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["key_green"] = Button(_("Translations"))
		self["key_red"] = Button(_("Latest Commits"))
		self["key_yellow"] = Button(_("Dmesg Info"))
		self["key_blue"] = Button(_("Memory Info"))
		sections = []
		AboutText = _("Model: ") + BRAND + " " + DISPLAYMODEL + "\n"
		if MODEL:
			AboutText += _("Hardware Type: ") + about.getHardwareTypeString() + "\n"
		if fileExists("/proc/stb/info/sn"):
			hwserial = open("/proc/stb/info/sn", "r").read().strip()
			AboutText += _("Hardware serial: ") + hwserial + "\n"
		cpu = about.getCPUInfoString()
		AboutText += _("ChipSet: ") + about.getChipSetString() + "\n"
		AboutText += _("CPU: ") + cpu + "\n"
		AboutText += _("CPU Manufacturer: ") + about.getCPUBrand() + "\n"
		AboutText += _("CPU Architecture: ") + about.getCPUArch() + "\n"
		sections.append((_("Receiver information"), AboutText))
		AboutText = _("Image: ") + about.getImageTypeString()
		# [WanWizard] Removed until we find a reliable way to determine the installation date
		# AboutText += _("Installed: ") + about.getFlashDateString() + "\n"
		enigmabranch = getEnigmaBranch()
		enigmaversion = _("Branch Enigma2: ") + enigmabranch
		self["EnigmaVersion"] = StaticText(enigmaversion)
		AboutText += "\n" + enigmaversion + "\n"
		if "+" in getE2Rev():
			AboutText += _("Enigma2 revision: ") + getE2Rev().split("+")[1] + "\n"
		AboutText += _("Build date: ") + about.getBuildDateString() + "\n"
		AboutText += _("DVB driver version: ") + about.getDriverInstalledDate() + "\n"
		AboutText += _("Kernel version: ") + about.getKernelVersionString() + "\n"
		GStreamerVersion = _("GStreamer version: ") + about.getGStreamerVersionString().replace("GStreamer", "")
		self["GStreamerVersion"] = StaticText(GStreamerVersion)
		AboutText += GStreamerVersion + "\n"
		FFmpegVersion = about.getFFmpegVersionString()
		self["FFmpegVersion"] = StaticText(FFmpegVersion)
		try:
			AboutText += FFmpegVersion + "\n"
		except Exception:
			pass
		AboutText += _("Python version: ") + about.getPythonVersionString() + "\n"
		AboutText += _("GCC version: ") + about.getGccVersion() + "\n"
		sections.append((_("Software"), AboutText))
		AboutText = ""
		AboutText += _("Enigma (re)starts: %d\n") % config.misc.startCounter.value
		AboutText += _("Enigma2 debug level: %d\n") % eGetEnigmaDebugLvl()
		fp_version = getFPVersion()
		if fp_version is None:
			fp_version = ""
		else:
			fp_version = _("Frontprocessor version: %s") % fp_version
			AboutText += fp_version
			self["FPVersion"] = StaticText(fp_version)
		if SystemInfo["HDMICEC"] and config.hdmicec.enabled.value:
			address = config.hdmicec.fixed_physical_address.value if config.hdmicec.fixed_physical_address.value != "0.0.0.0" else _("No fixed address set")
			AboutText += "\n" + _("HDMI-CEC Enabled") + ": " + address
		else:
			hdmicec_disabled = _("Disabled")
			AboutText += "\n" + _("HDMI-CEC %s") % hdmicec_disabled
		AboutText += "\n" + _("Uptime: ") + about.getBoxUptime()
		sections.append((_("System"), AboutText))
		AboutText = _('Skin & Resolution: %s (%sx%s)\n') % (config.skin.primary_skin.value.split('/')[0], getDesktop(0).size().width(), getDesktop(0).size().height())
		if BoxInfo.getItem("displaytype"):
			AboutText += _("Type Display: ") + BoxInfo.getItem("displaytype") + "\n"
		else:
			AboutText += _("No Display") + "\n"
		if getGraphicsInfo is not None:
			AboutText += graphicsInformation(getGraphicsInfo())
		sections.append((_("Graphics and display"), AboutText))
		servicemp3 = "ServiceMP3"
		servicehisilicon = "ServiceHisilicon"
		exteplayer3 = "ServiceExtEplayer3"
		gstplayer = "ServiceGstPlayer"
		if isPluginInstalled("ServiceApp"):
			if not isPluginInstalled("ServiceHisilicon"):
				if config.plugins.serviceapp.servicemp3.replace.value and config.plugins.serviceapp.servicemp3.player.value == "exteplayer3":
					player = f"{exteplayer3}"
				elif config.plugins.serviceapp.servicemp3.replace.value:
					player = f"{gstplayer}"
				elif isPluginInstalled("ServiceMP3"):
					player = f"{servicemp3}"
				else:
					player = f"{servicemp3}"
			elif isPluginInstalled("ServiceHisilicon"):
				if config.plugins.serviceapp.servicemp3.replace.value and config.plugins.serviceapp.servicemp3.player.value == "exteplayer3":
					player = f"{exteplayer3}"
				elif config.plugins.serviceapp.servicemp3.replace.value:
					player = f"{gstplayer}"
				else:
					player = f"{servicehisilicon}"
			elif isPluginInstalled("ServiceMP3"):
				player = f"{servicemp3}"
			else:
				player = f"{servicemp3}"
		else:
			if isPluginInstalled("ServiceMP3"):
				player = f"{servicemp3}"
			elif isPluginInstalled("ServiceHisilicon"):
				player = f"{servicehisilicon}"
			else:
				# player = _("Not installed")  old plugin used servicemp3.
				player = f"{servicemp3}"
		sections.append((_("Multimedia"), _("Player:") + f" {player}"))
		headingColor = skin.parameters.get("AboutHeadingColor", 0x0044a2ff)
		AboutText = "\n\n".join(
			(r"\c%08x" % headingColor) + title + r"\C" + "\n\n" +
			"\n".join("    " + line for line in text.splitlines())
			for title, text in sections
		)
		self["AboutScrollLabel"] = ScrollLabel(AboutText)
		self["actions"] = ActionMap(["ColorActionsAbout", "DirectionActions"], {
			"cancel": self.close,
			"ok": self.close,
			"red": self.showCommits,
			"green": self.showTranslationInfo,
			"blue": self.showMemoryInfo,
			"yellow": self.showTroubleshoot,
			"up": self["AboutScrollLabel"].pageUp,
			"down": self["AboutScrollLabel"].pageDown,
			"upUp": self.doNothing,
			"downUp": self.doNothing,
			"right": self["AboutScrollLabel"].pageDown,
			"left": self["AboutScrollLabel"].pageUp,
			"rightUp": self.doNothing,
			"leftUp": self.doNothing
		})

	def showTranslationInfo(self):
		self.session.open(TranslationInfo)

	def showCommits(self):
		self.session.open(CommitInfoDevelop)

	def showMemoryInfo(self):
		self.session.open(MemoryInfo)

	def showTroubleshoot(self):
		self.session.open(Troubleshoot)

	def doNothing(self):
		pass


class BenchmarkInformation(InformationBase):
	def __init__(self, session):
		InformationBase.__init__(self, session)
		self.skinName.insert(0, "BenchmarkInformation")
		self.setTitle(_("Benchmark Information"))
		self.cpuTypes = []
		self.cpuBenchmark = None
		self.cpuRating = None
		self.ramBenchmark = None

	def fetchInformation(self):
		self.informationTimer.stop()
		self.cpuTypes = []
		lines = []
		lines = fileReadLines("/proc/cpuinfo", lines, source=MODULE_NAME)
		for line in lines:
			if line.startswith("model name") or line.startswith("Processor"):  # HiSilicon use the label "Processor"!
				self.cpuTypes.append([x.strip() for x in line.split(":")][1])
		self.console.ePopen(["/usr/bin/dhry", "/usr/bin/dhry"], self.cpuBenchmarkFinished)
		# Serialise the tests for better accuracy.
		# self.console.ePopen(["/usr/bin/streambench", "/usr/bin/streambench"], self.ramBenchmarkFinished)
		for callback in self.onInformationUpdated:
			callback()

	def cpuBenchmarkFinished(self, result, retVal, extraArgs):
		for line in result.split("\n"):
			if line.startswith("Open Vision DMIPS"):
				self.cpuBenchmark = int([x.strip() for x in line.split(":")][1])
			if line.startswith("Open Vision CPU status"):
				self.cpuRating = [x.strip() for x in line.split(":")][1]
				if self.cpuRating == "Fast":
					self.cpuRating = _("Fast")
				elif self.cpuRating == "Normal":
					self.cpuRating = _("Normal")
				else:
					self.cpuRating = _("Slow")
		# Serialise the tests for better accuracy.
		self.console.ePopen(["/usr/bin/streambench", "/usr/bin/streambench"], self.ramBenchmarkFinished)
		for callback in self.onInformationUpdated:
			callback()

	def ramBenchmarkFinished(self, result, retVal, extraArgs):
		for line in result.split("\n"):
			if line.startswith("Open Vision copy rate"):
				self.ramBenchmark = float([x.strip() for x in line.split(":")][1])
		for callback in self.onInformationUpdated:
			callback()

	def refreshInformation(self):
		self.cpuBenchmark = None
		self.cpuRating = None
		self.ramBenchmark = None
		self.informationTimer.start(25)
		for callback in self.onInformationUpdated:
			callback()

	def displayInformation(self):
		info = []
		info.append(formatLine("H", "%s %s %s" % (_("Benchmark for"), BRAND, DISPLAYMODEL)))
		info.append("")
		for index, cpu in enumerate(self.cpuTypes):
			info.append(formatLine("P1", "CPU Core %d" % index, cpu))
		info.append("")
		info.append(formatLine("P1", _("CPU benchmark"), _("%d DMIPS per core") % self.cpuBenchmark if self.cpuBenchmark else _("Calculating benchmark...")))
		count = len(self.cpuTypes)
		if count > 1:
			info.append(formatLine("P1", _("Total CPU benchmark"), _("%d DMIPS with %d cores") % (self.cpuBenchmark * count, count) if self.cpuBenchmark else _("Calculating benchmark...")))
		info.append(formatLine("P1", _("CPU rating"), self.cpuRating if self.cpuRating else _("Calculating rating...")))
		info.append("")
		info.append(formatLine("P1", _("RAM benchmark"), _("%.2f MB/s copy rate") % self.ramBenchmark if self.ramBenchmark else _("Calculating benchmark...")))
		self["information"].setText("\n".join(info))


class Geolocation(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.setTitle(_("Geolocation Information"))
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["key_red"] = Button(_("Close"))
		self["AboutScrollLabel"] = ScrollLabel(_("Loading information, please wait..."))
		self["actions"] = ActionMap(["ColorActionsAbout", "SetupActions", "DirectionActions"], {
			"red": self.close,
			"ok": self.close,
			"cancel": self.close,
			"up": self.doNothing,
			"down": self.doNothing,
			"upUp": self.doNothing,
			"downUp": self.doNothing,
			"right": self.doNothing,
			"left": self.doNothing,
			"rightUp": self.doNothing,
			"leftUp": self.doNothing
		})
		deferred = deferToThread(geolocation.getGeolocationData, fields="continent,country,regionName,city,timezone,currency,lat,lon", useCache=True)
		deferred.addCallbacks(self.geolocationReady, self.geolocationFailed)

	def geolocationReady(self, data):
		if "AboutScrollLabel" not in self:
			return
		if not data:
			self["AboutScrollLabel"].setText(_("Requires internet connection"))
			return
		text = _("Information about your Geolocation data") + "\n\n"
		for key, label in (("continent", _("Continent: ")), ("country", _("Country: ")), ("regionName", _("State: ")),
			("city", _("City: ")), ("timezone", _("Timezone: ")), ("currency", _("Currency: ")),
			("lat", _("Latitude: ")), ("lon", _("Longitude: "))):
			value = data.get(key)
			if value is not None and value != "":
				text += label + "\t" + str(value) + "\n"
		self["AboutScrollLabel"].setText(text)

	def geolocationFailed(self, failure):
		print("[About] Unable to retrieve geolocation data: %s" % failure)
		self.geolocationReady({})

	def doNothing(self):
		pass


class TunerInformation(InformationBase):
	def __init__(self, session):
		InformationBase.__init__(self, session)
		self.skinName.insert(0, "TunerInformation")
		self.setTitle(_("Tuner Information"))

	def displayInformation(self):
		info = []
		info.append(formatLine("H", _("Detected tuners")))
		info.append("")
		nims = nimmanager.nimList()
		descList = []
		curIndex = -1
		if fileExists("/usr/bin/dvb-fe-tool"):
			import time
			try:
				cmd = 'dvb-fe-tool > /tmp/dvbfetool.txt ; dvb-fe-tool -f 1 >> /tmp/dvbfetool.txt ; cat /proc/bus/nim_sockets >> /tmp/dvbfetool.txt'
				res = Console().ePopen(cmd)
				time.sleep(0.1)
			except:
				pass
		for count in range(len(nims)):
			data = nims[count].split(": ")
			idx = data[0].strip("Tuner").strip()
			desc = data[1].strip()
			if descList and descList[curIndex]["desc"] == desc:
				descList[curIndex]["end"] = idx
			else:
				descList.append({
					"desc": desc,
					"start": idx,
					"end": idx
				})
				curIndex += 1
			count += 1
		for count in range(len(descList)):
			data = descList[count]["start"] if descList[count]["start"] == descList[count]["end"] else ("%s - %s" % (descList[count]["start"], descList[count]["end"]))
			info.append(formatLine("H", "Tuner %s:" % data))
			info.append(formatLine("", "%s" % descList[count]["desc"]))
		info.append(formatLine("H", _("Type Tuner"), "%s" % getTypeTuner())) if getTypeTuner() else ""
		# info.append("")
		# info.append(formatLine("H", _("Logical tuners")))  # Each tuner is a listed separately even if the hardware is common.
		# info.append("")
		# nims = nimmanager.nimListCompressed()
		# for count in range(len(nims)):
		# 	tuner, type = [x.strip() for x in nims[count].split(":", 1)]
		# 	info.append(formatLine("P1", tuner, type))
		info.append("")
		numSlots = 0
		dvbFeToolTxt = ""
		nimSlots = nimmanager.getSlotCount()
		for nim in range(nimSlots):
			dvbFeToolTxt += eDVBResourceManager.getInstance().getFrontendCapabilities(nim)
		dvbApiVersion = dvbFeToolTxt.splitlines()[0].replace("DVB API version: ", "").strip()
		info.append(formatLine("", _("DVB API"), _("New"))) if float(dvbApiVersion) > 5 else info.append(formatLine("", _("DVB API"), _("Old")))
		info.append(formatLine("", _("DVB API version"), dvbApiVersion))
		info.append("")
		info.append(formatLine("", _("Transcoding"), (_("Yes") if BoxInfo.getItem("transcoding") else _("No"))))
		info.append(formatLine("", _("MultiTranscoding"), (_("Yes") if BoxInfo.getItem("multitranscoding") else _("No"))))
		info.append("")
		if fileHas("/tmp/dvbfetool.txt", "Mode 2: DVB-S"):
			info.append(formatLine("", _("DVB-S2/C/T2 Combined"), (_("Yes"))))
		info.append(formatLine("", _("DVB-S2X"), (_("Yes") if fileHas("/tmp/dvbfetool.txt", "DVB-S2X") or pathExists("/proc/stb/frontend/0/t2mi") or pathExists("/proc/stb/frontend/1/t2mi") else _("No"))))
		info.append(formatLine("", _("DVB-S"), (_("Yes") if "DVBS" in dvbFeToolTxt or "DVB-S" in dvbFeToolTxt else _("No"))))
		info.append(formatLine("", _("DVB-T"), (_("Yes") if "DVBT" in dvbFeToolTxt or "DVB-T" in dvbFeToolTxt else _("No"))))
		info.append(formatLine("", _("DVB-C"), (_("Yes") if "DVBC" in dvbFeToolTxt or "DVB-C" in dvbFeToolTxt else _("No"))))
		info.append("")
		info.append(formatLine("", _("Multistream"), (_("Yes") if "MULTISTREAM" in dvbFeToolTxt else _("No"))))
		info.append("")
		info.append(formatLine("", _("ANNEX-A"), (_("Yes") if "ANNEX_A" in dvbFeToolTxt or "ANNEX-A" in dvbFeToolTxt else _("No"))))
		info.append(formatLine("", _("ANNEX-B"), (_("Yes") if "ANNEX_B" in dvbFeToolTxt or "ANNEX-B" in dvbFeToolTxt else _("No"))))
		info.append(formatLine("", _("ANNEX-C"), (_("Yes") if "ANNEX_C" in dvbFeToolTxt or "ANNEX-C" in dvbFeToolTxt else _("No"))))
		self["information"].setText("\n".join(info))


class Devices(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.setTitle(_("Storage Devices"))
		self["HDDHeader"] = StaticText(_("Detected devices:"))
		self["MountsHeader"] = StaticText(_("Network servers:"))
		self["nims"] = StaticText()
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		for count in (0, 1, 2, 3):
			self["Tuner" + str(count)] = StaticText("")
		self["hdd"] = StaticText()
		self["mounts"] = StaticText()
		self.list = []
		self.activityTimer = eTimer()
		self.activityTimer.timeout.get().append(self.populate2)
		self["key_red"] = Button(_("Close"))
		self["actions"] = ActionMap(["SetupActions", "ColorActionsAbout", "TimerEditActions"], {
			"cancel": self.close,
			"red": self.close,
			"save": self.close,
			"right": self.doNothing,
			"left": self.doNothing
		})
		self.onLayoutFinish.append(self.populate)

	def populate(self):
		self.mountinfo = ''
		self["actions"].setEnabled(False)
		scanning = _("Please wait while scanning for devices...")
		self["hdd"].setText(scanning)
		self['mounts'].setText(scanning)
		self.activityTimer.start(1)

	def populate2(self):
		self.activityTimer.stop()
		self.Console = Console()
		self.hddlist = harddiskmanager.HDDList()
		self.list = []
		if self.hddlist:
			for count in range(len(self.hddlist)):
				hdd = self.hddlist[count][1]
				hddp = self.hddlist[count][0]
				if "ATA" in hddp:
					hddp = hddp.replace('ATA', '')
					hddp = hddp.replace('Internal', 'ATA Bus ')
				free = hdd.Totalfree()
				if ((float(free) / 1024) / 1024) >= 1:
					freeline = _("Free") + ":" + " " + str(round(((float(free) / 1024) / 1024), 2)) + " TB"
				elif (free / 1024) >= 1:
					freeline = _("Free") + ":" + " " + str(round((float(free) / 1024), 2)) + " GB"
				elif free >= 1:
					freeline = _("Free") + ":" + " " + str(free) + " MB"
				elif "Generic(STORAGE" in hddp:
					continue
				else:
					freeline = _("Free") + ":" + " " + _("full")
				line = "%s      %s" % (hddp, freeline)
				self.list.append(line)
		self.list = '\n'.join(self.list)
		self["hdd"].setText(self.list)
		self.Console.ePopen(["df -mh | grep -v '^Filesystem'"], self.Stage1Complete)

	def Stage1Complete(self, result, retval, extra_args=None):
		result = result.replace('\n                        ', ' ').split('\n')
		self.mountinfo = ""
		for line in result:
			self.parts = line.split()
			if line and self.parts[0] and (self.parts[0].startswith('192') or self.parts[0].startswith('//192')):
				line = line.split()
				ipaddress = line[0]
				mounttotal = line[1]
				mountfree = line[3]
				if self.mountinfo:
					self.mountinfo += "\n"
				self.mountinfo += "%s (%sB, %sB %s)" % (ipaddress, mounttotal, mountfree, _("free"))
		if pathExists("/media/autofs"):
			for entry in sorted(listdir("/media/autofs")):
				mountEntry = join("/media/autofs", entry)
				self.mountinfo += _("\n %s " % (mountEntry))
		if self.mountinfo:
			self["mounts"].setText(self.mountinfo)
		else:
			self["mounts"].setText(_('none'))
		self["actions"].setEnabled(True)

	def doNothing(self):
		pass


class SystemNetworkInfo(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.skinName = ["SystemNetworkInfo", "WlanStatus"]
		self.setTitle(_("Network"))
		self.AboutText = ""
		self.iface = None
		self.iStatus = None
		self.LinkState = False
		self.console = Console()
		self["LabelBSSID"] = StaticText()
		self["LabelESSID"] = StaticText()
		self["LabelQuality"] = StaticText()
		self["LabelSignal"] = StaticText()
		self["LabelBitrate"] = StaticText()
		self["LabelEnc"] = StaticText()
		self["BSSID"] = StaticText()
		self["ESSID"] = StaticText()
		self["quality"] = StaticText()
		self["signal"] = StaticText()
		self["bitrate"] = StaticText()
		self["enc"] = StaticText()
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["IFtext"] = StaticText()
		self["IF"] = StaticText()
		self["Statustext"] = StaticText()
		self["statuspic"] = MultiPixmap()
		self["statuspic"].setPixmapNum(1)
		self["statuspic"].show()
		self["devicepic"] = MultiPixmap()
		self["AboutScrollLabel"] = ScrollLabel()
		self["key_red"] = StaticText(_("Close"))
		self["actions"] = ActionMap(["SetupActions", "ColorActionsAbout", "DirectionActions"], {
			"cancel": self.close,
			"ok": self.close,
			"up": self.doNothing,
			"down": self.doNothing,
			"upUp": self.doNothing,
			"downUp": self.doNothing,
			"right": self.doNothing,
			"left": self.doNothing,
			"rightUp": self.doNothing,
			"leftUp": self.doNothing,
			"downRepeated": self.doNothing,
			"upRepeated": self.doNothing
		})
		self.createScreen()
		if iNetwork.isWirelessInterface(self.iface):
			try:
				from Plugins.SystemPlugins.WirelessLan.Wlan import iStatus
				self.iStatus = iStatus
			except:
				pass
			self.resetList()
		self.onClose.append(self.cleanup)
		self.onLayoutFinish.append(self.updateStatusbar)

	def createScreen(self):
		if hasattr(self, "AboutText"):
			self.iface = "eth0"
			eth0 = about.getIfConfig('eth0')
			if 'addr' in eth0:
				self.AboutText += _("IP:") + "\t" + "\t" + eth0['addr'] + "\n"
				if 'netmask' in eth0:
					self.AboutText += _("Netmask:") + "\t" + eth0['netmask'] + "\n"
				if 'hwaddr' in eth0:
					self.AboutText += _("MAC:") + "\t" + "\t" + eth0['hwaddr'] + "\n"
				self.iface = 'eth0'
			eth1 = about.getIfConfig('eth1')
			if 'addr' in eth1:
				self.AboutText += _("IP:") + "\t" + "\t" + eth1['addr'] + "\n"
				if 'netmask' in eth1:
					self.AboutText += _("Netmask:") + "\t" + eth1['netmask'] + "\n"
				if 'hwaddr' in eth1:
					self.AboutText += _("MAC:") + "\t" + "\t" + eth1['hwaddr'] + "\n"
				self.iface = 'eth1'
			ra0 = about.getIfConfig('ra0')
			if 'addr' in ra0:
				self.AboutText += _("IP:") + "\t" + "\t" + ra0['addr'] + "\n"
				if 'netmask' in ra0:
					self.AboutText += _("Netmask:") + "\t" + ra0['netmask'] + "\n"
				if 'hwaddr' in ra0:
					self.AboutText += _("MAC:") + "\t" + "\t" + ra0['hwaddr'] + "\n"
				self.iface = 'ra0'
			wlan0 = about.getIfConfig('wlan0')
			if 'addr' in wlan0:
				self.AboutText += _("IP WLAN:") + "\t" + "\t" + wlan0['addr'] + "\n"
				if 'netmask' in wlan0:
					self.AboutText += _("Netmask:") + "\t" + wlan0['netmask'] + "\n"
				if 'hwaddr' in wlan0:
					self.AboutText += _("MAC:") + "\t" + "\t" + wlan0['hwaddr'] + "\n"
				self.iface = 'wlan0'
			wlan3 = about.getIfConfig('wlan3')
			if 'addr' in wlan3:
				self.AboutText += _("IP:") + "\t" + "\t" + wlan3['addr'] + "\n"
				if 'netmask' in wlan3:
					self.AboutText += _("Netmask:") + "\t" + wlan3['netmask'] + "\n"
				if 'hwaddr' in wlan3:
					self.AboutText += _("MAC:") + "\t" + "\t" + wlan3['hwaddr'] + "\n"
				self.iface = 'wlan3'
			transferred = about.getIfTransferredData(self.iface)
			if transferred is None:
				print("[About] No transfer counters available for %s" % self.iface)
			rx_bytes, tx_bytes = transferred or ("", "")
			if rx_bytes[2:3] and not rx_bytes[3:4]:
				self.AboutText += _("Bytes received:") + "\t" + rx_bytes + " Bytes" + "\n"
			elif rx_bytes[3:4] and not rx_bytes[4:5]:
				self.AboutText += _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:1] + " (KB)" + "\n"
			elif rx_bytes[4:5] and not rx_bytes[5:6]:
				self.AboutText += _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:2] + " (KB)" + "\n"
			elif rx_bytes[5:6] and not rx_bytes[6:7]:
				self.AboutText += _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:3] + " (KB)" + "\n"
			elif rx_bytes[6:7] and not rx_bytes[7:8]:
				self.AboutText += "\n" + _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:1] + " (MB)" + "\n"
			elif rx_bytes[7:8] and not rx_bytes[8:9]:
				self.AboutText += "\n" + _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:2] + " (MB)" + "\n"
			elif rx_bytes[8:9] and not rx_bytes[9:10]:
				self.AboutText += "\n" + _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:3] + " (MB)" + "\n"
			elif rx_bytes[9:10] and not rx_bytes[10:11]:
				self.AboutText += "\n" + _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:1] + " (GB)" + "\n"
			elif rx_bytes[10:11] and not rx_bytes[10:12]:
				self.AboutText += "\n" + _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:2] + " (GB)" + "\n"
			elif rx_bytes[10:12] and not rx_bytes[10:13]:
				self.AboutText += "\n" + _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:3] + " (GB)" + "\n"
			else:
				if rx_bytes[0:1] > str(0):
					self.AboutText += "\n" + _("Bytes received:") + "\t" + rx_bytes + "\t" + rx_bytes[0:1] + " (TB)" + "\n"
			if tx_bytes[2:3] and not tx_bytes[3:4]:
				self.AboutText += _("Bytes sent:") + "\t" + tx_bytes + " Bytes" + "\n"
			elif tx_bytes[3:4] and not tx_bytes[4:5]:
				self.AboutText += _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:1] + " (KB)" + "\n"
			elif tx_bytes[4:5] and not tx_bytes[5:6]:
				self.AboutText += _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:2] + " (KB)" + "\n"
			elif tx_bytes[5:6] and not tx_bytes[6:7]:
				self.AboutText += _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:3] + " (KB)" + "\n"
			elif tx_bytes[6:7] and not tx_bytes[7:8]:
				self.AboutText += _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:1] + " (MB)" + "\n"
			elif tx_bytes[7:8] and not tx_bytes[8:9]:
				self.AboutText += _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:2] + " (MB)" + "\n"
			elif tx_bytes[8:9] and not tx_bytes[9:10]:
				self.AboutText += _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:3] + " (MB)" + "\n"
			elif tx_bytes[9:10] and not tx_bytes[10:11]:
				self.AboutText += "\n" + _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:1] + " (GB)" + "\n"
			elif tx_bytes[10:11] and not tx_bytes[10:12]:
				self.AboutText += "\n" + _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:2] + " (GB)" + "\n"
			else:
				if tx_bytes[0:1] > str(0):
					self.AboutText += "\n" + _("Bytes sent:") + "\t" + tx_bytes + "\t" + tx_bytes[0:3] + " (GB)" + "\n"
			self["AboutScrollLabel"].setText(self.AboutText)
			deferred = deferToThread(getPublicNetworkInformation)
			deferred.addCallbacks(self.publicNetworkInformationReady, self.publicNetworkInformationFailed)
			self.console.ePopen(['/sbin/ifconfig ' + self.iface], self.getIPv6Address)
			self.console.ePopen(['ethtool ' + self.iface], self.SpeedFinished)
		else:
			self.exit()

	def publicNetworkInformationReady(self, result):
		if not hasattr(self, "AboutText"):
			return
		data, address = result
		isp = data.get("isp") or _("None")
		if data.get("org"):
			isp += " " + data["org"]
		self.AboutText += "\n" + _("ISP: ") + "\t\t" + isp + "\n"
		self.AboutText += _("Mobile: ") + "\t\t" + (_("Yes") if data.get("mobile") else _("No")) + "\n"
		self.AboutText += _("Proxy: ") + "\t\t" + (_("Yes") if data.get("proxy") else _("No")) + "\n"
		self.AboutText += _("IPv4 public address:") + "\t" + (str(address) if address else _("None")) + "\n"
		self["AboutScrollLabel"].setText(self.AboutText)

	def publicNetworkInformationFailed(self, failure):
		print("[About] Unable to retrieve public network information: %s" % failure)
		self.publicNetworkInformationReady(({}, None))

	def getIPv6Address(self, result, retval, extra_args):
		if hasattr(self, "AboutText"):
			ipv6address = result.split('\n')
			# print(ipv6address)
			for line in ipv6address:  # get IPv6
				if "inet6 addr:" in line:
					if "Global" in line:
						ipv6address = line.split('/')[0].replace("inet6 addr: ", "").replace(" Scope:Global", "").replace(" ", "")
						self.AboutText += _("IPv6 public address:") + "\t" + ipv6address + "\n"
					else:
						ipv6address = line.split('/')[0].replace("inet6 addr: ", "").replace(" ", "")
						self.AboutText += _("IPv6 address prefix:") + "\t" + ipv6address + "\n"
			self["AboutScrollLabel"].setText(self.AboutText)

	def SpeedFinished(self, result, retval, extra_args):
		if hasattr(self, "AboutText"):
			result_tmp = result.split('\n')
			for line in result_tmp:
				if "Speed:" in line:
					speed = line.split(': ')[1][:-4] if "Unknown" not in line else _("Unknown")
					self.AboutText += _("Speed:") + "\t" + "\t" + speed + _(' Mb/s')
			hostname = open('/proc/sys/kernel/hostname').read()
			self.AboutText += "\n" + _("Hostname:") + "\t" + "\t" + hostname + "\n"
			self["AboutScrollLabel"].setText(self.AboutText)

	def cleanup(self):
		if self.iStatus:
			self.iStatus.stopWlanConsole()

	def resetList(self):
		if self.iStatus:
			self.iStatus.getDataForInterface(self.iface, self.getInfoCB)

	def getInfoCB(self, data, status):
		if data:
			if status:
				if self.iface == 'wlan0' or self.iface == 'wlan3' or self.iface == 'ra0':
					if not status[self.iface]["accesspoint"]:
						accesspoint = _("Unknown")
					else:
						if status[self.iface]["accesspoint"] == "Not-Associated":
							accesspoint = _("Not-Associated")
							essid = _("No connection")
						else:
							accesspoint = status[self.iface]["accesspoint"]
					if 'BSSID' in self:
						self.AboutText += _('Accesspoint:') + '\t' + accesspoint + '\n'
					if 'ESSID' in self:
						if not status[self.iface]["essid"]:
							essid = _("Unknown")
						else:
							if status[self.iface]["essid"] == "off":
								essid = _("No connection")
							else:
								essid = status[self.iface]["essid"]
						self.AboutText += _('SSID:') + '\t' + '\t' + essid + '\n'
					if 'quality' in self:
						if not status[self.iface]["quality"]:
							quality = _("Unknown")
						else:
							quality = status[self.iface]["quality"]
						self.AboutText += _('Link quality:') + '\t' + quality + '\n'
					if 'bitrate' in self:
						if not status[self.iface]["bitrate"]:
							bitrate = _("Unknown")
						else:
							if status[self.iface]["bitrate"] == '0':
								bitrate = _("Unsupported")
							else:
								bitrate = str(status[self.iface]["bitrate"]) + " Mb/s"
						self.AboutText += _('Bitrate:') + '\t' + '\t' + bitrate + '\n'
					if 'signal' in self:
						if not status[self.iface]["signal"]:
							signal = _("Unknown")
						else:
							signal = status[self.iface]["signal"]
						self.AboutText += _('Signal strength:') + '\t' + str(signal) + '\n'
					if 'enc' in self:
						if not status[self.iface]["encryption"]:
							encryption = _("Unknown")
						else:
							if status[self.iface]["encryption"] == "off":
								if accesspoint == "Not-Associated":
									encryption = _("Disabled")
								else:
									encryption = _("Unsupported")
							else:
								encryption = _("Enabled")
						self.AboutText += _('Encryption:') + '\t' + '\t' + encryption + '\n'
					if ((status[self.iface]["essid"] and status[self.iface]["essid"] == "off") or
						not status[self.iface]["accesspoint"] or
						status[self.iface]["accesspoint"] == "Not-Associated"):
						self.LinkState = False
						self["statuspic"].setPixmapNum(1)
						self["statuspic"].show()
					else:
						self.LinkState = True
						iNetwork.checkNetworkState(self.checkNetworkCB)
					self["AboutScrollLabel"].setText(self.AboutText)

	def exit(self):
		self.close(True)

	def updateStatusbar(self):
		self["IFtext"].setText(_("Network:"))
		self["Statustext"].setText(_("Link:"))
		if iNetwork.isWirelessInterface(self.iface):
			self["IF"].setText(iNetwork.getFriendlyAdapterName(self.iface))
			self["devicepic"].setPixmapNum(1)
			try:
				self.iStatus.getDataForInterface(self.iface, self.getInfoCB)
			except:
				self["statuspic"].setPixmapNum(1)
				self["statuspic"].show()
		else:
			if glob("/etc/rc2.d/S*zerotier") or glob("/etc/rc2.d/S*openvpn"):
				self["IF"].setText(_("LAN connection"))
			else:
				if self.iface:
					self["IF"].setText(iNetwork.getFriendlyAdapterName(self.iface))
			try:
				if self.iface:
					iNetwork.getLinkState(self.iface, self.dataAvail)
			except Exception:
				pass
			self["devicepic"].setPixmapNum(0)
		self["devicepic"].show()

	def dataAvail(self, data):
		for line in data.splitlines():
			line = line.strip()
			if 'Link detected:' in line:
				if "yes" in line:
					self.LinkState = True
				else:
					self.LinkState = False
		if self.LinkState:
			iNetwork.checkNetworkState(self.checkNetworkCB)
		else:
			self["statuspic"].setPixmapNum(1)
			self["statuspic"].show()

	def checkNetworkCB(self, data):
		try:
			if iNetwork.getAdapterAttribute(self.iface, "up") is True:
				if self.LinkState:
					if data <= 2:
						self["statuspic"].setPixmapNum(0)
					else:
						self["statuspic"].setPixmapNum(1)
				else:
					self["statuspic"].setPixmapNum(1)
			else:
				self["statuspic"].setPixmapNum(1)
			self["statuspic"].show()
		except:
			pass

	def doNothing(self):
		pass


class SystemMemoryInfo(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.skinName = ["SystemMemoryInfo", "About"]
		self.setTitle(_("Memoria Ram & Flash"))
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["AboutScrollLabel"] = ScrollLabel()
		self["key_red"] = Button(_("Close"))
		self["actions"] = ActionMap(["SetupActions", "ColorActionsAbout"], {
			"cancel": self.close,
			"ok": self.close,
			"red": self.close,
			"left": self.doNothing,
			"right": self.doNothing
		})
		out_lines = open("/proc/meminfo").readlines()
		self.AboutText = "RAM" + '\n\n'
		RamTotal = "-"
		RamFree = "-"
		for lidx in range(len(out_lines) - 1):
			tstLine = out_lines[lidx].split()
			if "MemTotal:" in tstLine:
				MemTotal = out_lines[lidx].split()
				self.AboutText += _("Total memory:") + "\t" + "\t" + MemTotal[1][0:3] + " MB" + "\n" if MemTotal[1][5:6] and not MemTotal[1][6:7] else _("Total memory:") + "\t" + "\t" + MemTotal[1][0:1] + "." + MemTotal[1][1:4] + " MB" + "\n"
			if "MemFree:" in tstLine:
				MemFree = out_lines[lidx].split()
				self.AboutText += _("Free memory:") + "\t" + "\t" + MemFree[1][0:3] + " MB" + "\n" if MemFree[1][5:6] and not MemFree[1][6:7] else _("Free memory:") + "\t" + "\t" + MemFree[1][0:1] + "." + MemFree[1][1:4] + " MB" + "\n"
			if "Buffers:" in tstLine:
				Buffers = out_lines[lidx].split()
				self.AboutText += _("Buffers:") + "\t" + "\t" + Buffers[1][0:2] + " MB" + "\n" if Buffers[1][4:5] else _("Buffers:") + "\t" + "\t" + Buffers[1][0:1] + " MB" + "\n"
			if "Cached:" in tstLine:
				Cached = out_lines[lidx].split()
				if Cached[1][3:4] and not Cached[1][4:5]:
					self.AboutText += _("Cached:") + "\t" + "\t" + Cached[1][0:1] + " MB" + "\n"
				elif Cached[1][4:5] and not Cached[1][5:6]:
					self.AboutText += _("Cached:") + "\t" + "\t" + Cached[1][0:2] + " MB" + "\n"
				elif Cached[1][5:6] and not Cached[1][6:7]:
					self.AboutText += _("Cached:") + "\t" + "\t" + Cached[1][0:3] + " MB" + "\n"
				else:
					self.AboutText += _("Cached:") + "\t" + "\t" + Cached[1][0:1] + " GB" + "\n"
			if "SwapTotal:" in tstLine:
				SwapTotal = out_lines[lidx].split()
				if SwapTotal[1][0:3] == "0":
					self.AboutText += _("Total swap:") + "\t" + "\t" + SwapTotal[1][0:2] + "\n"
				elif SwapTotal[1][3:4] and not SwapTotal[1][4:5]:
					self.AboutText += _("Total swap:") + "\t" + "\t" + SwapTotal[1][0:1] + " MB" + "\n"
				elif SwapTotal[1][4:5] and not SwapTotal[1][5:6]:
					self.AboutText += _("Total swap:") + "\t" + "\t" + SwapTotal[1][0:2] + " MB" + "\n"
				elif SwapTotal[1][5:6]:
					self.AboutText += _("Total swap:") + "\t" + "\t" + SwapTotal[1][0:3] + " MB" + "\n"
				else:
					self.AboutText += _("Total swap:") + "\t" + "\t" + SwapTotal[1][0:1] + " GB" + "\n"
			if "SwapFree:" in tstLine:
				SwapFree = out_lines[lidx].split()
				if SwapFree[1][0:3] == "0":
					self.AboutText += _("Free swap:") + "\t" + "\t" + SwapFree[1][0:2] + "\n"
				elif SwapFree[1][3:4] and not SwapFree[1][4:5]:
					self.AboutText += _("Free swap:") + "\t" + "\t" + SwapFree[1][0:1] + " MB" + "\n"
				elif SwapFree[1][4:5] and not SwapFree[1][5:6]:
					self.AboutText += _("Free swap:") + "\t" + "\t" + SwapFree[1][0:2] + " MB" + "\n"
				elif SwapFree[1][5:6]:
					self.AboutText += _("Free swap:") + "\t" + "\t" + SwapFree[1][0:3] + " MB" + "\n"
				else:
					self.AboutText += _("Free swap:") + "\t" + "\t" + SwapFree[1][0:1] + " GB" + "\n"
		self["actions"].setEnabled(False)
		self.Console = Console()
		self.Console.ePopen(["df -mh / | grep -v '^Filesystem'"], self.Stage1Complete2)

	def Stage1Complete2(self, result, retval, extra_args=None):
		flash = str(result).replace('\n', '')
		flash = flash.split()
		RamTotal = flash[1]
		RamFree = flash[3]
		self.AboutText += "\n\nFLASH" + '\n\n'
		self.AboutText += _("Total:") + "\t" + "\t" + RamTotal.replace('G', ' G').replace('M', ' M') + "B" + "\n"
		self.AboutText += _("Free") + ":" + "\t" + "\t" + RamFree.replace('G', ' G').replace('M', ' M') + "B" + "\n\n"
		if fileHas("/var/log/dmesg", "Memory: "):
			with open("/var/log/dmesg", "r") as ramsystem:
				for ram in ramsystem.readlines():
					if "Memory: " in ram:
						ram = ram.split("Memory: ")[1]
						available = ram.split("K/")[0]
						convertavailable = "GB" if int(available) >= 1000000 else "MB"
						total = ram.split("/")[1].split("K")[0]
						converttotal = "GB" if int(total) >= 1000000 else "MB"
						kernel = ram.split("K kernel code")[0].split("(")[1]
						rwdata = ram.split("K rwdata")[0].split(", ")[1]
						rodata = ram.split("K rodata")[0].split("a, ")[1]
						init = ram.split("K init")[0].split("rodata, ")[1]
						rambss = ram.split("K bss")[0].split("init, ")[1]
						reserved = ram.split("K reserved")[0].split("s, ")[1]
						cmareserved = ram.split("K cma-reserved")[0].split("d, ")[1]
						highmem = ram.split("K highmem")[0].split("cma-reserved, ")[1]
						sizeAvailable = (format_string("%.1f", int(available) / 1000000) if int(available) >= 1000000 else format_string("%.1f", int(available) / 1000))
						sizeTotal = (format_string("%.1f", int(total) / 1000000) if int(total) >= 1000000 else format_string("%.1f", int(total) / 1000))
						sizeKernel = format_string("%.1f", int(kernel) / 1000)
						sizerwdata = format_string("%.1f", int(rwdata) / 1000)
						sizerodata = format_string("%.1f", int(rodata) / 1000)
						sizeinit = format_string("%.1f", int(init) / 1000)
						sizebss = format_string("%.1f", int(rambss) / 1000)
						sizereserved = format_string("%.1f", int(reserved) / 1000)
						sizecmareserved = format_string("%.1f", int(cmareserved) / 1000)
						sizehighmem = format_string("%.1f", int(highmem) / 1000)
						self.AboutText += _("Manufacturer distribution:\n") + sizeAvailable + " " + f"{convertavailable}" + " " + _("Available") + " " + _("of") + " " + sizeTotal + " " + f"{converttotal}" + " " + "Total" + "\n" + _("Reserved") + ":" + " " + sizereserved + " " + "MB" + "\n" + _("Reserved to contiguous memory") + ":" + " " + sizecmareserved + " " + "MB" + "\n" + _("Reserved for high memory") + ":" + " " + sizehighmem + " " + "MB" + "\n" + _("Kernel") + ":" + " " + sizeKernel + " " + "MB" + "\n" + _("rwdata") + ":" + " " + sizerwdata + " " + "MB" + "\n" + _("rodata") + ":" + " " + sizerodata + " " + "MB" + "\n" + _("init") + ":" + " " + sizeinit + " " + "MB" + "\n" + _("bss") + ":" + " " + sizebss + " " + "MB"
						break
		self["AboutScrollLabel"].setText(self.AboutText)
		self["actions"].setEnabled(True)

	def doNothing(self):
		pass


class TranslationInfo(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.setTitle(_("Translation"))
		self["key_red"] = StaticText(_("Close"))
		info = _("TRANSLATOR_INFO")
		self["TranslationInfo"] = StaticText(info)
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		# don't remove the string out of the _(), or it can't be "translated" anymore.
		# TRANSLATORS: Add here whatever should be shown in the "translator" about screen, up to 6 lines (use \n for newline)
		if info == "TRANSLATOR_INFO":
			info = "(N/A)"
		infolines = _("").split("\n")
		infomap = {}
		for x in infolines:
			L = x.split(': ')
			if len(L) != 2:
				continue
			(type, value) = L
			infomap[type] = value
		print(infomap)
		translator_name = infomap.get("Language-Team", "none")
		if translator_name == "none":
			translator_name = infomap.get("Last-Translator", "")
		self["TranslatorName"] = StaticText(translator_name)
		self["actions"] = ActionMap(["SetupActions"], {
			"cancel": self.close,
			"ok": self.close,
			"right": self.doNothing,
			"left": self.doNothing
		})

	def doNothing(self):
		pass


class CommitInfoDevelop(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.session = session
		self.skinName = "CommitInfoDevelop"
		self.setTitle(_("Latest Commits"))
		self["AboutScrollLabel"] = ScrollLabel(_("Please wait"))
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["key_red"] = StaticText(_("Close"))
		self["key_text"] = StaticText(_("Left / Right"))
		self["actions"] = ActionMap(["OkCancelActions", "DirectionActions", "ColorActions"], {
			"cancel": self.close,
			"red": self.close,
			"ok": self.close,
			"up": self["AboutScrollLabel"].pageUp,
			"down": self["AboutScrollLabel"].pageDown,
			"left": self.left,
			"right": self.right,
			"downUp": self.doNothing,
			"upUp": self.doNothing,
			"rightUp": self.doNothing,
			"leftUp": self.doNothing,
			"downRepeated": self.doNothing,
			"upRepeated": self.doNothing,
			"leftRepeated": self.doNothing,
			"rightRepeated": self.doNothing
		})
		try:
			branch = "?sha=" + "-".join(about.getEnigmaVersionString().split("-")[3:])
		except:
			branch = ""
		self.project = 0
		self.projects = [
			("https://api.github.com/repos/norhap/enigma2/commits", "Enigma2"),
			("https://api.github.com/repos/OpenPLi/openpli-oe-core/commits", "OpenPLi Oe Core"),
			("https://api.github.com/repos/norhap/enigma2-plugins/commits", "Enigma2 Plugins"),
			("https://api.github.com/repos/norhap/openvision-core-plugin/commits", "Plugin Vision Core"),
			("https://api.github.com/repos/norhap/OctEtFHD-skin/commits", "Skin OpenVision FHD"),
			("https://api.github.com/repos/oe-alliance/OpenWebif/commits", "OpenWebif 2.0")
		]
		self.cachedProjects = {}
		self.Timer = eTimer()
		self.Timer.callback.append(self.readGithubCommitLogs)
		self.Timer.start(50, True)

	def readGithubCommitLogs(self):
		url = self.projects[self.project][0]
		commitlog = ""
		from datetime import datetime
		from json import loads
		from urllib.request import urlopen
		try:
			commitlog += 80 * '-' + '\n'
			commitlog += url.split('/')[-2] + '\n'
			commitlog += 80 * '-' + '\n'
			try:
				# OpenPli 5.0 uses python 2.7.11 and here we need to bypass the certificate check
				from ssl import _create_unverified_context
				log = loads(urlopen(url, timeout=5, context=_create_unverified_context()).read())
			except:
				log += _("No log: please try later again")
			for c in log:
				creator = c['commit']['author']['name']
				title = c['commit']['message']
				date = datetime.strptime(c['commit']['committer']['date'], '%Y-%m-%dT%H:%M:%SZ').strftime('%x %X')
				commitlog += date + ' ' + creator + '\n' + title + 2 * '\n'
			commitlog = commitlog
			self.cachedProjects[self.projects[self.project][1]] = commitlog
		except:
			commitlog += _("The repository is not public or there is no access.")
		self["AboutScrollLabel"].setText(commitlog)

	def updateCommitLogs(self):
		if self.projects[self.project][1] in self.cachedProjects:
			self["AboutScrollLabel"].setText(self.cachedProjects[self.projects[self.project][1]])
		else:
			self["AboutScrollLabel"].setText(_("Please wait"))
			self.Timer.start(50, True)

	def left(self):
		self.project = self.project == 0 and len(self.projects) - 1 or self.project - 1
		self.updateCommitLogs()

	def right(self):
		self.project = self.project != len(self.projects) - 1 and self.project + 1 or 0
		self.updateCommitLogs()

	def doNothing(self):
		pass


class MemoryInfo(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self["key_red"] = StaticText(_("Close"))
		self["key_green"] = Label(_("Refresh"))
		self["key_blue"] = Label(_("Clear"))
		self['lmemtext'] = Label()
		self['lmemvalue'] = Label()
		self['rmemtext'] = Label()
		self['rmemvalue'] = Label()
		self['pfree'] = Label()
		self['pused'] = Label()
		self["slide"] = ProgressBar()
		self["slide"].setValue(100)
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["actions"] = ActionMap(["ColorActionsAbout"], {
			"cancel": self.close,
			"red": self.close,
			"ok": self.getMemoryInfo,
			"green": self.getMemoryInfo,
			"blue": self.clearMemory,
		})
		self["params"] = MemoryInfoSkinParams()
		self['info'] = Label(_("This info is for developers only.\nFor normal users it is not relevant.\nPlease don't panic if you see values displayed looking suspicious!"))
		self.setTitle(_("Memory Info"))
		self.onLayoutFinish.append(self.getMemoryInfo)

	def getMemoryInfo(self):
		try:
			ltext = rtext = ""
			lvalue = rvalue = ""
			mem = 1
			free = 0
			rows_in_column = self["params"].rows_in_column
			for i, line in enumerate(open('/proc/meminfo', 'r')):
				s = line.strip().split(None, 2)
				if len(s) == 3:
					name, size, units = s
				elif len(s) == 2:
					name, size = s
					units = ""
				else:
					continue
				if name.startswith("MemTotal"):
					mem = int(size)
				if name.startswith("MemFree") or name.startswith("Buffers") or name.startswith("Cached"):
					free += int(size)
				if i < rows_in_column:
					ltext += "".join((name, "\n"))
					lvalue += "".join((size, " ", units, "\n"))
				else:
					rtext += "".join((name, "\n"))
					rvalue += "".join((size, " ", units, "\n"))
			self['lmemtext'].setText(ltext)
			self['lmemvalue'].setText(lvalue)
			self['rmemtext'].setText(rtext)
			self['rmemvalue'].setText(rvalue)
			self["slide"].setValue(int(100.0 * (mem - free) / mem + 0.25))
			self['pfree'].setText("%.1f %s" % (100. * free / mem, '%'))
			self['pused'].setText("%.1f %s" % (100. * (mem - free) / mem, '%'))
		except Exception as e:
			print("[About] getMemoryInfo FAIL:", e)

	def clearMemory(self):
		eConsoleAppContainer().execute("sync")
		open("/proc/sys/vm/drop_caches", "w").write("3")
		self.getMemoryInfo()


class MemoryInfoSkinParams(GUIComponent):
	def __init__(self):
		GUIComponent.__init__(self)
		self.rows_in_column = 25

	def applySkin(self, desktop, screen):
		if self.skinAttributes:
			attribs = []
			for (attrib, value) in self.skinAttributes:
				if attrib == "rowsincolumn":
					self.rows_in_column = int(value)
			self.skinAttributes = attribs
			applySkin = GUIComponent
		return applySkin()

	GUI_WIDGET = eLabel


class Troubleshoot(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.setTitle(_("Troubleshoot"))
		self["AboutScrollLabel"] = ScrollLabel(_("Please wait"))
		self["key_red"] = StaticText(_("Close"))
		self["key_green"] = Button()
		self["lab1"] = StaticText(_("norhap"))
		self["lab2"] = StaticText(_("Report problems to:"))
		self["lab3"] = StaticText(_("telegram @norhap"))
		self["lab4"] = StaticText(_("Sources are available at:"))
		self["lab5"] = StaticText(_("https://github.com/norhap"))
		self["actions"] = ActionMap(["OkCancelActions", "DirectionActions", "ColorActionsAbout"], {
			"cancel": self.close,
			"up": self["AboutScrollLabel"].pageUp,
			"down": self["AboutScrollLabel"].pageDown,
			"moveUp": self["AboutScrollLabel"].homePage,
			"moveDown": self["AboutScrollLabel"].endPage,
			"left": self.left,
			"right": self.right,
			"red": self.red,
			"green": self.green,
			"upUp": self.doNothing,
			"downUp": self.doNothing,
			"rightUp": self.doNothing,
			"leftUp": self.doNothing,
			"downRepeated": self.doNothing,
			"upRepeated": self.doNothing,
			"leftRepeated": self.doNothing,
			"rightRepeated": self.doNothing
		})
		self.container = eConsoleAppContainer()
		self.container.appClosed.append(self.appClosed)
		self.container.dataAvail.append(self.dataAvail)
		self.commandIndex = 0
		self.updateOptions()
		self.onLayoutFinish.append(self.run_console)

	def left(self):
		self.commandIndex = (self.commandIndex - 1) % len(self.commands)
		self.updateKeys()
		self.run_console()

	def right(self):
		self.commandIndex = (self.commandIndex + 1) % len(self.commands)
		self.updateKeys()
		self.run_console()

	def red(self):
		if self.commandIndex >= self.numberOfCommands:
			self.session.openWithCallback(self.removeAllLogfiles, MessageBox, _("Do you want to remove all the crash logfiles"), default=False)
		else:
			self.close()

	def green(self):
		if self.commandIndex >= self.numberOfCommands:
			try:
				command = self.commands[self.commandIndex]
				remove(command[4:] if command.startswith("cat ") else command.rsplit(" ", 1)[1])
			except:
				pass
			self.updateOptions()
		self.run_console()

	def removeAllLogfiles(self, answer):
		if answer:
			for fileName in self.getLogFilesList() + self.getDebugFilesList():
				try:
					remove(fileName)
				except:
					pass
			self.updateOptions()
			self.run_console()

	def appClosed(self, retval):
		if retval:
			self["AboutScrollLabel"].setText(_("An error occurred - Please try again later"))

	def dataAvail(self, data):
		self["AboutScrollLabel"].appendText(data.decode())

	def run_console(self):
		self["AboutScrollLabel"].setText("")
		self.setTitle("%s - %s" % (_("Troubleshoot"), self.titles[self.commandIndex]))
		command = self.commands[self.commandIndex]
		if command.startswith("cat "):
			try:
				self["AboutScrollLabel"].setText(open(command[4:], "r").read())
			except:
				self["AboutScrollLabel"].setText(_("Logfile does not exist anymore"))
		else:
			try:
				if self.container.execute(command):
					raise Exception("failed to execute: " + command)
			except Exception as e:
				self["AboutScrollLabel"].setText("%s\n%s" % (_("An error occurred - Please try again later"), e))

	def cancel(self):
		self.container.appClosed.remove(self.appClosed)
		self.container.dataAvail.remove(self.dataAvail)
		self.container = None
		self.close()

	def getDebugFilesList(self):
		import glob
		return [x for x in sorted(glob.glob("/home/root/logs/enigma2_debug_*.log"), key=lambda x: isfile(x) and getmtime(x))]

	def getLogFilesList(self):
		paths = set(glob("/mnt/hdd/*.log"))
		for folder in (config.crash.debugPath.value, "/home/root/logs", "/tmp"):
			paths.update(glob(join(folder, "enigma2_crash*.log")))
		return sorted((path for path in paths if isfile(path)), key=getmtime)

	def updateOptions(self):
		self.titles = ["dmesg", "ifconfig", "df", "top", "ps", "messages"]
		self.commands = ["dmesg", "ifconfig", "df -h", "top -n 1", "ps -l", "cat /var/volatile/log/messages"]
		install_log = "/home/root/autoinstall.log"
		if isfile(install_log):
			self.titles.append("%s" % install_log)
			self.commands.append("cat %s" % install_log)
		self.numberOfCommands = len(self.commands)
		fileNames = self.getLogFilesList()
		if fileNames:
			totalNumberOfLogfiles = len(fileNames)
			logfileCounter = 1
			for fileName in reversed(fileNames):
				self.titles.append("logfile %s (%s/%s)" % (fileName, logfileCounter, totalNumberOfLogfiles))
				self.commands.append("cat %s" % (fileName))
				logfileCounter += 1
		fileNames = self.getDebugFilesList()
		if fileNames:
			totalNumberOfLogfiles = len(fileNames)
			logfileCounter = 1
			for fileName in reversed(fileNames):
				self.titles.append("debug log %s (%s/%s)" % (fileName, logfileCounter, totalNumberOfLogfiles))
				self.commands.append("tail -n 2500 %s" % (fileName))
				logfileCounter += 1
		self.commandIndex = min(len(self.commands) - 1, self.commandIndex)
		self.updateKeys()

	def updateKeys(self):
		self["key_red"].setText(_("Close") if self.commandIndex < self.numberOfCommands else _("Remove all logfiles"))
		self["key_green"].setText(_("Refresh") if self.commandIndex < self.numberOfCommands else _("Remove this logfile"))

	def doNothing(self):
		pass
