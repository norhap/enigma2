# -*- coding: utf-8 -*-
import mmap
import re

from enigma import ePicLoad, eTimer, getDesktop
from os import listdir
from os.path import dirname, exists, isdir, join
from traceback import print_exc

import skin
from skin import DEFAULT_SKIN, DEFAULT_DISPLAY_SKIN, EMERGENCY_NAME, EMERGENCY_SKIN, domScreens
from Components.ActionMap import HelpableNumberActionMap
from Components.config import config, configfile
from Components.Pixmap import Pixmap
from Components.Sources.List import List
from Components.Sources.StaticText import StaticText
from Screens.HelpMenu import HelpableScreen
from Screens.InfoBar import InfoBar
from Screens.Menu import Menu
from Screens.MessageBox import MessageBox
from Screens.Screen import Screen
from Screens.Standby import TryQuitMainloop, QUIT_RESTART
from Tools.Directories import resolveFilename, SCOPE_GUISKIN, SCOPE_LCDSKIN, SCOPE_SKINS, fileReadXML
# from xml.etree.ElementTree import parse


class SkinSelector(Screen, HelpableScreen):
	skin = ["""
	<screen name="SkinSelector" position="center,center" size="%d,%d">
		<widget name="preview" position="center,%d" size="%d,%d" alphaTest="blend" />
		<widget source="skins" render="Listbox" position="center,%d" size="%d,%d" enableWrapAround="1" scrollbarMode="showOnDemand">
			<convert type="TemplatedMultiContent">
				{
				"template": [
					MultiContentEntryText(pos = (%d, 0), size = (%d, %d), font = 0, flags = RT_HALIGN_LEFT | RT_VALIGN_CENTER, text = 1),
					MultiContentEntryText(pos = (%d, 0), size = (%d, %d), font = 0, flags = RT_HALIGN_RIGHT | RT_VALIGN_CENTER, text = 2)
				],
				"fonts": [gFont("Regular",%d)],
				"itemHeight": %d
				}
			</convert>
		</widget>
		<widget source="description" render="Label" position="center,e-%d" size="%d,%d" font="Regular;%d" verticalAlignment="center" />
		<widget source="key_red" render="Label" position="%d,e-%d" size="%d,%d" backgroundColor="key_red" font="Regular;%d" foregroundColor="key_text" horizontalAlignment="center" verticalAlignment="center" />
		<widget source="key_green" render="Label" position="%d,e-%d" size="%d,%d" backgroundColor="key_green" font="Regular;%d" foregroundColor="key_text" horizontalAlignment="center" verticalAlignment="center" />
	</screen>""",
		670, 570,
		10, 356, 200,
		230, 650, 240,
		10, 350, 30,
		370, 260, 30,
		25,
		30,
		85, 650, 25, 20,
		10, 50, 140, 40, 20,
		160, 50, 140, 40, 20]

	def __init__(self, session, screenTitle=_("Skin Selection")):
		Screen.__init__(self, session, mandatoryWidgets=["description", "skins"])
		HelpableScreen.__init__(self)

		element = domScreens.get("SkinSelector", (None, None))[0]
		Screen.setTitle(self, screenTitle)
		self.dataDirRoot = resolveFilename(SCOPE_SKINS)
		self.config = config.skin.primary_skin
		self.current = skin.currentPrimarySkin  # This changes at runtime, always read it from the module.
		self.xmlList = ["skin.xml"]
		self.onChangedEntry = []
		self["skins"] = List(enableWrapAround=True)
		self["preview"] = Pixmap()
		self["key_red"] = StaticText(_("Cancel"))
		self["key_green"] = StaticText(_("Save"))
		self["description"] = StaticText(_("Please wait... Loading list..."))
		self["actions"] = HelpableNumberActionMap(self, ["OkActions", "DirectionActions", "ColorActions", "ConfigListActions"], {
			"upUp": self.doNothing,
			"downUp": self.doNothing,
			"rightUp": self.doNothing,
			"leftUp": self.doNothing,
			"upRepeated": self.up,
			"downRepeated": self.down,
			"leftRepeated": self.up,
			"rightRepeated": self.down,
			"ok": (self.save, _("Save and activate the currently selected skin")),
			"cancel": (self.cancel, _("Cancel any changes to the currently active skin")),
			"close": (self.cancelRecursive, _("Cancel any changes to the currently active skin and exit all menus")),
			"red": (self.cancel, _("Cancel any changes to the currently active skin")),
			"green": (self.save, _("Save and activate the currently selected skin")),
			"up": (self.up, _("Move to the previous skin")),
			"down": (self.down, _("Move to the next skin")),
			"left": (self.left, _("Move to the previous page")),
			"right": (self.right, _("Move to the next page"))
		}, -1, description=_("Skin Selection Actions"))
		self.picload = ePicLoad()
		self.picload.PictureData.get().append(self.showPic)
		self.applyTimer = eTimer()
		self.applyTimer.callback.append(self.applyWithoutRestart)
		self.onLayoutFinish.append(self.layoutFinished)

	def showPic(self, picInfo=""):
		ptr = self.picload.getData()
		if ptr is not None:
			self["preview"].instance.setPixmap(ptr.__deref__())

	def layoutFinished(self):
		self.picload.setPara((self["preview"].instance.size().width(), self["preview"].instance.size().height(), 1, 1, 1, 1, "#ff000000"))
		self.refreshList()

	def refreshList(self):
		emergency = _("Emergency")
		default = _("Default")
		defaultPicon = _("Picon")
		current = _("Current")
		displayPicon = join(dirname(DEFAULT_DISPLAY_SKIN), "skin_display_picon.xml")
		displayGrautec = join(dirname(DEFAULT_DISPLAY_SKIN), "skin_display_grautec.xml")
		skinList = []
		# Find and list the available skins...
		for directory in [directory for directory in listdir(self.dataDirRoot) if isdir(join(self.dataDirRoot, directory))]:
			previewPath = join(self.dataDirRoot, directory)
			for skinFile in self.xmlList:
				path = join(directory, skinFile)
				skinPath = join(self.dataDirRoot, path)
				if exists(skinPath):
					# with open(skinPath, "r") as file:  # second XML file checking method.
					# try:
					# parseDone = parse(file)
					# except Exception:
					# parseError = _("File error %s") % skin
					# parseDone = False
					parseDone = fileReadXML(skinPath)
					parseError = _("File error %s") % path
					resolution = None
					if skinFile == "skin.xml":
						try:
							with open(skinPath, "rb") as fd:
								resolutions = {
									"480": _("NTSC"),
									"576": _("PAL"),
									"720": _("HD"),
									"1080": _("FHD"),
									"2160": _("4K"),
									"4320": _("8K"),
									"8640": _("16K")
								}
								mm = mmap.mmap(fd.fileno(), 0, prot=mmap.PROT_READ)
								skinheight = re.search(br"\<?resolution.*?\syres\s*=\s*\"(\d+)\"", mm).group(1)
								resolution = skinheight and resolutions.get(skinheight.decode(), None)
								mm.close()
						except:
							pass
						print("[SkinSelector] Resolution of skin '%s': '%s'." % (skinPath, "Unknown" if resolution is None else resolution))
						# Code can be added here to reject unsupported resolutions.
					# The "piconprev.png" image should be "prevpicon.png" to keep it with its partner preview image.
					preview = join(previewPath, "piconprev.png" if skinFile == "skin_display_picon.xml" else "prev.png")
					if path == EMERGENCY_SKIN:
						list = [EMERGENCY_NAME, emergency, directory, path, resolution, preview]
					elif path == DEFAULT_SKIN:
						list = [directory, default, directory, path, resolution, preview]
					elif path == DEFAULT_DISPLAY_SKIN:
						list = [DEFAULT_DISPLAY_SKIN.split(".")[0].split("/")[1], default, directory, path, DEFAULT_DISPLAY_SKIN.split("/skin_")[1], preview]
					elif path == displayPicon:
						list = [displayPicon.split(".")[0].split("/")[1], defaultPicon, directory, path, displayPicon.split("/skin_")[1], preview]
					elif path == displayGrautec:
						list = [displayGrautec.split(".")[0].split("/")[1], default, directory, path, displayGrautec.split("/skin_")[1], preview]
					else:
						list = [directory, "", directory, path, resolution, preview]
					if not parseDone:
						list[1] = parseError
					elif path == self.current and "fallback" in path:
						list[1] = "%s %s" % (current, emergency)
					elif path == self.current and EMERGENCY_NAME in path:
						list[1] = current
					elif path != self.current and EMERGENCY_NAME in path:
						list[1] = default
					elif path == self.current:
						list[1] = current
					list.append("%s (%s)" % (list[0], list[1]) if list[1] else list[0])
					if list[1]:
						list[1] = "<%s>" % list[1]
					# 0=SortKey, 1=Label, 2=Flag, 3=Directory, 4=Skin, 5=Resolution, 6=Preview, 7=Label + Flag
					skinList.append(tuple([list[0].upper()] + list))
		skinList.sort()
		self["skins"].setList(skinList)
		# Set the list pointer to the current skin...
		for index in range(len(skinList)):
			if skinList[index][4] == self.config.value:
				self["skins"].setIndex(index)
				break
		self.loadPreview()

	def loadPreview(self):
		self.currentSelectedSkin = self["skins"].getCurrent()
		preview, resolution, path = self.currentSelectedSkin[6], self.currentSelectedSkin[5], self.currentSelectedSkin[4]
		self.changedEntry()
		if not exists(preview):
			preview = resolveFilename(SCOPE_GUISKIN, "noprev.png")
		self.picload.startDecode(preview)
		if path == self.config.value:
			self["description"].setText(_("Press OK to keep the currently selected skin %s.") % resolution)
		else:
			self["description"].setText(_("Press OK to activate the selected skin %s.") % resolution)

	def cancel(self):
		self.close(False)

	def cancelRecursive(self):
		self.close(True)

	def save(self):
		label, path = self.currentSelectedSkin[1], self.currentSelectedSkin[4]
		if path == self.config.value:
			if path == self.current:
				print("[SkinSelector] Selected skin: '%s' (Unchanged!)" % join(self.dataDirRoot, path))
				self.cancel()
			else:
				print("[SkinSelector] Selected skin: '%s' (Trying to restart again!)" % join(self.dataDirRoot, path))
				if self.canApplyWithoutRestart(path):
					self.askHowToApply(label)
					return
				restartBox = self.session.openWithCallback(self.restartGUI, MessageBox, _("To apply the selected '%s' skin the GUI needs to restart.\nWould you like to restart the GUI now?") % label, MessageBox.TYPE_YESNO)
				restartBox.setTitle(_("SkinSelector: Restart GUI"))
		elif path == self.current:
			print("[SkinSelector] Selected skin: '%s' (Pending skin '%s' cancelled!)" % (join(self.dataDirRoot, path), join(self.dataDirRoot, self.config.value)))
			self.config.value = path
			self.config.save()
			self.cancel()
		else:
			print("[SkinSelector] Selected skin: '%s'" % join(self.dataDirRoot, path))
			if self.canApplyWithoutRestart(path):
				self.askHowToApply(label)
				return
			restartBox = self.session.openWithCallback(self.restartGUI, MessageBox, _("To save and apply the selected '%s' skin the GUI needs to restart.\nWould you like to save the selection and restart the GUI now?") % label, MessageBox.TYPE_YESNO)
			restartBox.setTitle(_("SkinSelector: Restart GUI"))

	def canApplyWithoutRestart(self, path):
		if self.config is not config.skin.primary_skin or hasattr(self.session, "pip"):
			return False
		# Only the InfoBar and the menus being closed may be waiting below this screen.
		dialogs = [dialog[0] for dialog in self.session.dialog_stack]
		if not dialogs or dialogs[0] is not InfoBar.instance or not all(isinstance(dialog, Menu) for dialog in dialogs[1:]):
			return False
		dom = fileReadXML(join(self.dataDirRoot, path))
		resolution = None if dom is None else dom.find("output/resolution")
		if resolution is None:
			return False
		size = getDesktop(skin.GUI_SKIN_ID).size()
		return (resolution.get("xres"), resolution.get("yres")) == (str(size.width()), str(size.height()))

	def askHowToApply(self, label):
		choices = [(_("Apply now without restarting"), "apply"), (_("Save and restart the GUI"), "restart")]
		applyBox = self.session.openWithCallback(self.applyAnswer, MessageBox, _("The '%s' skin can be applied without restarting the GUI.\nHow would you like to apply it?") % label, MessageBox.TYPE_YESNO, list=choices)
		applyBox.setTitle(_("Skin Selection"))

	def applyAnswer(self, answer):
		if answer == "apply":
			self["actions"].setEnabled(False)
			self["description"].setText(_("Please wait..."))
			self.applyTimer.start(100, True)  # Let the message be painted, loading a skin blocks the GUI for a moment.
		else:
			self.restartGUI(answer == "restart")

	def applyWithoutRestart(self):
		path = self.currentSelectedSkin[4]
		self.config.value = path
		self.config.save()
		configfile.save()
		try:
			skin.reloadSkins()
			if skin.currentPrimarySkin != path:
				raise ValueError(f"skin '{path}' could not be loaded")
			self.session.reloadDialogs(exclude=[self] + [dialog[0] for dialog in self.session.dialog_stack[1:]])
		except Exception:
			print("[SkinSelector] Unable to apply the skin without restarting, the GUI will be restarted!")
			print_exc()
			self["actions"].setEnabled(True)
			self.session.open(TryQuitMainloop, QUIT_RESTART)
			return
		self.close(True)  # The remaining menus still use the previous skin.

	def restartGUI(self, answer):
		if answer:
			self.config.value = self.currentSelectedSkin[4]
			self.config.save()
			self.session.open(TryQuitMainloop, QUIT_RESTART)
		self.refreshList()

	def up(self):
		self["skins"].up()
		self.loadPreview()

	def down(self):
		self["skins"].down()
		self.loadPreview()

	def left(self):
		self["skins"].pageUp()
		self.loadPreview()

	def right(self):
		self["skins"].pageDown()
		self.loadPreview()

	# For summary screen.
	def changedEntry(self):
		for x in self.onChangedEntry:
			x()

	def createSummary(self):
		return SkinSelectorSummary

	def getCurrentName(self):
		current = self["skins"].getCurrent()[1]
		if current:
			current = current.replace("_", " ")
		return current

	def doNothing(self):
		pass


class LcdSkinSelector(SkinSelector):
	def __init__(self, session, screenTitle=_("Display Selection")):
		SkinSelector.__init__(self, session, screenTitle=screenTitle)
		self.skinName = ["LcdSkinSelector", "SkinSelector"]
		self.dataDirRoot = resolveFilename(SCOPE_LCDSKIN)
		self.config = config.skin.display_skin
		self.current = skin.currentDisplaySkin
		self.xmlList = ["skin_display.xml", "skin_display_picon.xml", "skin_display_grautec.xml"]


class SkinSelectorSummary(Screen):
	def __init__(self, session, parent):
		Screen.__init__(self, session, parent=parent)
		self["Name"] = StaticText("")
		if self.addWatcher not in self.onShow:
			self.onShow.append(self.addWatcher)
		if self.removeWatcher not in self.onHide:
			self.onHide.append(self.removeWatcher)

	def addWatcher(self):
		if hasattr(self.parent, "onChangedEntry"):
			self.parent.onChangedEntry.append(self.selectionChanged)
			self.selectionChanged()

	def removeWatcher(self):
		if hasattr(self.parent, "onChangedEntry"):
			self.parent.onChangedEntry.remove(self.selectionChanged)

	def selectionChanged(self):
		self["Name"].text = self.parent.getCurrentName()
