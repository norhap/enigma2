from glob import glob
from xml.etree.ElementTree import parse

from enigma import eTimer

from skin import findSkinScreen
from Components.ActionMap import NumberActionMap, ActionMap
from Components.Button import Button
from Components.config import ConfigDictionarySet, NoSave, config, configfile
from Components.NimManager import nimmanager  # This import, although not defined, is necessary for the search and scan menu  # noqa: F401
from Components.Pixmap import Pixmap
from Components.PluginComponent import plugins
from Components.SystemInfo import BoxInfo, SystemInfo
from Components.Sources.List import List
from Components.Sources.StaticText import StaticText
from Plugins.Plugin import PluginDescriptor
from Screens.MessageBox import MessageBox
from Screens.ParentalControlSetup import ProtectedScreen
from Screens.Screen import Screen
from Screens.Setup import Setup, getSetupTitle
from Tools.BoundFunction import boundFunction
from Tools.Directories import SCOPE_SKINS, resolveFilename
from Tools.LoadPixmap import LoadPixmap

# Read the menu
with open(resolveFilename(SCOPE_SKINS, "menu.xml"), "r") as file:
	mdom = parse(file)

imageCache = {}
lastKey = None


def default_skin():
	for line in open("/etc/enigma2/settings"):
		if "config.skin.primary_skin" not in line:
			return default_skin


def MenuEntryName(name):
	def splitUpperCase(name, maxlen):
		for c in range(len(name), 0, -1):
			if name[c - 1].isupper() and c - 1 and c - 1 <= maxlen:
				return name[:c - 1] + "-:-" + name[c - 1:]
		return name

	def splitLowerCase(name, maxlen):
		for c in range(len(name), 0, -1):
			if name[c - 1].islower() and c - 1 and c - 1 <= maxlen:
				return name[:c - 1] + "-:-" + name[c - 1:]
		return name

	def splitName(name, maxlen):
		for s in (" ", "-", "/"):
			pos = name.rfind(s, 0, maxlen + 1)
			if pos > 1:
				return [name[:pos + 1] if pos + 1 <= maxlen and s != " " else name[:pos], name[pos + 1:]]
		return splitUpperCase(name, maxlen).split("-:-", 1)

	maxrow = 3
	maxlen = 18
	namesplit = []
	if len(name) > maxlen and maxrow > 1:
		namesplit = splitName(name, maxlen)
		if len(namesplit) == 1 or (len(namesplit) == 2 and len(namesplit[1]) > maxlen * (maxrow - 1)):
			tmp = splitLowerCase(name, maxlen).split("-:-", 1)
			if len(tmp[0]) > len(namesplit[0]) or len(namesplit) < 2:
				namesplit = tmp
		for x in range(1, maxrow):
			if len(namesplit) > x and len(namesplit) < maxrow and len(namesplit[x]) > maxlen:
				tmp = splitName(namesplit[x], maxlen)
				if len(tmp) == 1 or (len(tmp) == 2 and len(tmp[1]) > maxlen * (maxrow - x)):
					tmp = splitLowerCase(namesplit[x], maxlen).split("-:-", 1)
				if len(tmp) == 2:
					namesplit.pop(x)
					namesplit.extend(tmp)
			else:
				break
	return name if len(namesplit) < 2 else "\n".join(namesplit)


class title_History():
	def __init__(self):
		self.thistory = ""

	def reset(self):
		self.thistory = ""

	def reducehistory(self):
		history_len = len(self.thistory.split(">"))
		if history_len < 3:
			self.reset()
			return
		if self.thistory == "":
			return
		result = self.thistory.rsplit(">", 2)
		if result[0] == "":
			self.reset()
			return
		self.thistory = result[0] + "> "


t_history = title_History()


class MenuSummary(Screen):
	def __init__(self, session, parent):
		Screen.__init__(self, session, parent=parent)
		self["Title"] = StaticText(parent.getTitle())


class MenuFade:
	def initMenuFade(self):
		self.menuFadeTimer = eTimer()
		self.menuFadeTimer.callback.append(self.menuFadeStep)
		self.menuFadeHandoffTimer = eTimer()
		self.menuFadeHandoffTimer.callback.append(self.finishMenuFadeHandoff)
		self.menuFadeLevel = 10
		self.menuFadeDirection = 0
		self.menuFadeAction = None
		self.menuFadeOwned = False
		self.menuFadeFailed = False
		self.menuFadeRunningAction = False
		self.menuFadeMaps = []
		self.menuFadeInfoBars = []
		self.onHide.append(self.hideMenuFade)
		self.onClose.append(self.cancelMenuFade)

	def menuFadeEnabled(self):
		return bool(SystemInfo.get("CanChangeOsdAlpha") and config.usage.menu_fade.value and not self.menuFadeFailed and not BoxInfo.getItem("e2egl"))

	def pauseInfoBarDimming(self):
		self.menuFadeInfoBars = []
		for screen, _ in self.session.dialog_stack:
			if all(hasattr(screen, name) for name in ("DimmingTimer", "unDimmingTimer", "hideTimer", "lastResetAlpha")):
				screen.DimmingTimer.stop()
				screen.unDimmingTimer.stop()
				screen.hideTimer.stop()
				self.menuFadeInfoBars.append(screen)

	def writeMenuAlpha(self, value):
		try:
			with open(SystemInfo["CanChangeOsdAlpha"], "w") as alpha:
				alpha.write(str(value))
			return True
		except OSError as error:
			print(f"[Menu] Unable to set OSD alpha: {error}")
			self.menuFadeFailed = True
			return False

	def cancelMenuFade(self):
		self.menuFadeTimer.stop()
		self.menuFadeHandoffTimer.stop()
		self.menuFadeDirection = 0
		self.menuFadeAction = None
		for action in self.menuFadeMaps:
			action.setEnabled(True)
		self.menuFadeMaps = []
		if self.menuFadeOwned:
			if self.writeMenuAlpha(config.av.osd_alpha.value):
				for screen in self.menuFadeInfoBars:
					if hasattr(screen, "lastResetAlpha"):
						screen.lastResetAlpha = True
			else:
				print("[Menu] Unable to restore OSD alpha; check the receiver's OSD transparency control.")
			self.menuFadeOwned = False
		self.menuFadeInfoBars = []
		self.menuFadeLevel = 10

	def hideMenuFade(self):
		if not self.menuFadeRunningAction:
			self.cancelMenuFade()

	def finishMenuFadeHandoff(self):
		current = self.session.current_dialog
		if current is not self and isinstance(current, MenuFade) and current.menuFadeOwned and current.shown:
			self.menuFadeOwned = False
		self.cancelMenuFade()

	def runMenuFadeAction(self, action):
		self.menuFadeRunningAction = True
		completed = False
		try:
			action()
			completed = True
		finally:
			self.menuFadeRunningAction = False
			current = self.session.current_dialog
			if current is not self and isinstance(current, MenuFade) and current.menuFadeOwned and current.shown:
				# The new menu owns the global alpha until its fade completes.
				self.menuFadeOwned = False
			elif completed and self.menuFadeOwned and current is self and not self.session.in_exec and self.session.dialog_stack:
				parent, was_shown = self.session.dialog_stack[-1]
				if was_shown and isinstance(parent, MenuFade) and not parent.shown and not parent.menuFadeOwned and parent.instance and parent.menuFadeEnabled():
					# Session restores the parent asynchronously; keep a fallback timer for interruptions.
					parent.menuFadeOwned = True
					parent.menuFadeInfoBars = self.menuFadeInfoBars
					parent.menuFadeHandoffTimer.start(1, True)
					self.menuFadeOwned = False
			self.cancelMenuFade()

	def show(self):
		handoff = self.menuFadeHandoffTimer.isActive()
		self.menuFadeHandoffTimer.stop()
		if not self.menuFadeEnabled() or (self.shown and self.already_shown) or not self.instance:
			if handoff:
				self.cancelMenuFade()
			return Screen.show(self)
		self.pauseInfoBarDimming()
		self.menuFadeOwned = True
		if not self.writeMenuAlpha(0):
			self.cancelMenuFade()
			return Screen.show(self)
		self.menuFadeLevel = 0
		self.menuFadeDirection = 1
		try:
			Screen.show(self)
		except Exception:
			self.cancelMenuFade()
			raise
		if self.menuFadeDirection and self.shown:
			self.menuFadeTimer.start(20, True)

	def fadeMenuAction(self, action):
		if self.menuFadeRunningAction:
			action()
			return
		if self.menuFadeDirection == -1:
			return
		if not self.menuFadeEnabled() or not self.execing or not self.shown or self.session.current_dialog is not self:
			action()
			return
		if self.menuFadeOwned and self.menuFadeLevel == 0:
			self.runMenuFadeAction(action)
			return
		self.menuFadeTimer.stop()
		if not self.menuFadeOwned:
			self.pauseInfoBarDimming()
			self.menuFadeOwned = True
			self.menuFadeLevel = 10
		self.menuFadeAction = action
		self.menuFadeDirection = -1
		self.menuFadeMaps = [item for item in self.values() if isinstance(item, ActionMap) and item.enabled]
		for item in self.menuFadeMaps:
			item.setEnabled(False)
		self.menuFadeTimer.start(20, True)

	def menuFadeStep(self):
		if not self.menuFadeEnabled():
			action = self.menuFadeAction
			self.cancelMenuFade()
			if action:
				action()
			return
		self.menuFadeLevel = max(0, min(10, self.menuFadeLevel + self.menuFadeDirection))
		value = config.av.osd_alpha.value * self.menuFadeLevel // 10
		if not self.writeMenuAlpha(value):
			action = self.menuFadeAction
			self.cancelMenuFade()
			if action:
				action()
			return
		if self.menuFadeDirection == 1 and self.menuFadeLevel == 10:
			self.cancelMenuFade()
		elif self.menuFadeDirection == -1 and self.menuFadeLevel == 0:
			action = self.menuFadeAction
			self.menuFadeAction = None
			self.menuFadeDirection = 0
			self.runMenuFadeAction(action)
		else:
			self.menuFadeTimer.start(20, True)

	def close(self, *retval):
		self.fadeMenuAction(lambda: Screen.close(self, *retval))


class Menu(MenuFade, Screen, ProtectedScreen):
	ALLOW_SUSPEND = True

	def okbuttonClick(self):
		global lastKey
		if self.number:
			self["menu"].setIndex(self.number - 1)
		self.resetNumberKey()
		selection = self["menu"].getCurrent()
		if selection and selection[1]:
			lastKey = selection[2]
			if self.menuID == "shutdown" and selection[2] in ("restart_enigma", "restart_enigma_debug", "restart", "deep_standby"):
				if self.menuFadeDirection == -1:
					return
				# Avoid revealing the old framebuffer while the quit screen is being painted.
				self.cancelMenuFade()
				selection[1]()
			else:
				self.fadeMenuAction(selection[1])

	def execText(self, text):
		exec(text)

	def runScreen(self, arg):
		# arg[0] is the module (as string)
		# arg[1] is Screen inside this module
		# plus possible arguments, as
		# string (as we want to reference
		# stuff which is just imported)
		if arg[0] != "":
			exec("from %s import %s" % (arg[0], arg[1].split(",")[0]), globals())
			self.openDialog(*eval(arg[1]))

	def nothing(self):  # dummy
		pass

	def openDialog(self, *dialog):  # in every layer needed
		self.session.openWithCallback(self.menuClosed, *dialog)

	def openSetup(self, dialog):
		self.session.openWithCallback(self.menuClosed, Setup, dialog)

	def addMenu(self, destList, menu):
		requires = menu.get("requires")
		if requires:
			if requires[0] == "!":
				if SystemInfo.get(requires[1:], False):
					return
			elif not SystemInfo.get(requires, False):
				return

		MenuTitle = _(menu.get("text", "??"))
		key = menu.get("key", "undefined")
		weight = menu.get("weight", 50)
		x = menu.get("flushConfigOnClose")
		if x:
			a = boundFunction(self.session.openWithCallback, self.menuClosedWithConfigFlush, Menu, menu)
		else:
			a = boundFunction(self.session.openWithCallback, self.menuClosed, Menu, menu)
		# TODO add check if !empty(menu.childNodes)
		destList.append((MenuTitle, a, key, weight))

	def getMenuEntryImage(self, key):
		global imageCache
		image = imageCache.get(key)
		picturefile = glob(f'{resolveFilename(SCOPE_SKINS)}'f'{config.skin.primary_skin.value.replace("skin.xml", "")}*/{key}.png')
		print(f"[Menu] menuimage '{key}.png")
		for menuimage in picturefile:
			image = LoadPixmap(menuimage, cached=True)
		return image

	def menuClosedWithConfigFlush(self, *res):
		configfile.save()
		self.menuClosed(*res)

	def menuClosed(self, *res):
		global lastKey
		if res and res[0]:
			lastKey = None
			self.close(True)
		elif len(self.list) == 1:
			self.close()
		else:
			self.createMenuList()

	def addItem(self, destList, menu):
		requires = menu.get("requires")
		if requires:
			if requires[0] == "!":
				if SystemInfo.get(requires[1:], False):
					return
			elif not SystemInfo.get(requires, False):
				return
		conditional = menu.get("conditional")
		if conditional and not eval(conditional):
			return
		item_text = menu.get("text", "")
		key = menu.get("key", "undefined")
		image = self.getMenuEntryImage(key)
		weight = menu.get("weight", 50)
		for x in menu:
			if x.tag == "screen":
				module = x.get("module")
				screen = x.get("screen")

				if screen is None:
					screen = module

				# print(module, screen)
				if module:
					module = "Screens." + module
				else:
					module = ""

				# check for arguments. they will be appended to the
				# openDialog call
				args = x.text or ""
				screen += ", " + args

				destList.append((_(item_text or "??"), boundFunction(self.runScreen, (module, screen)), key, weight))
				return
			elif x.tag == "code":
				destList.append((_(item_text or "??"), boundFunction(self.execText, x.text), key, weight))
				return
			elif x.tag == "setup":
				id = x.get("id")
				if item_text == "":
					item_text = _(getSetupTitle(id))
				else:
					item_text = _(item_text)
				destList.append((item_text, boundFunction(self.openSetup, id), key, weight))
				return
		destList.append((item_text, self.nothing, key, weight))

	def sortByName(self, listentry):
		return listentry[0].lower()

	def __init__(self, session, parent):
		self.parentmenu = parent
		Screen.__init__(self, session)
		self.initMenuFade()
		self.menulength = 0
		self["key_blue"] = StaticText("")
		self["menu"] = List([])
		self["menuimage"] = Pixmap()
		self.showNumericHelp = False
		self.createMenuList()
		ProtectedScreen.__init__(self)
		# for the skin: first try a menu_<menuID>, then Menu
		self.skinName = []
		if self.menuID is not None:
			if config.usage.menutype.value == "horzanim" and findSkinScreen("Animmain"):
				self.skinName.append("Animmain")
			elif config.usage.menutype.value == "horzicon" and findSkinScreen("Iconmain"):
				self.skinName.append("Iconmain")
			else:
				self.skinName.append("menu_" + self.menuID)
		self.skinName.append("Menu")

		self["actions"] = NumberActionMap(["OkCancelActions", "MenuActions", "NumberActions", "HelpActions", "ColorActions"], {
			"ok": self.okbuttonClick,
			"cancel": self.closeNonRecursive,
			"menu": self.closeRecursive,
			"0": self.keyNumberGlobal,
			"1": self.keyNumberGlobal,
			"2": self.keyNumberGlobal,
			"3": self.keyNumberGlobal,
			"4": self.keyNumberGlobal,
			"5": self.keyNumberGlobal,
			"6": self.keyNumberGlobal,
			"7": self.keyNumberGlobal,
			"8": self.keyNumberGlobal,
			"9": self.keyNumberGlobal,
			"displayHelp": self.showHelp,
			"blue": self.keyBlue,
		})
		title = parent.get("title", "") or None
		title = _(parent.get("text", ""))
		title = self.__class__.__name__ == "MenuSort" and _("Menusort (%s)") % title or title
		if title is None:
			title = _(parent.get("text", ""))
		else:
			t_history.reset()
		self["title"] = StaticText(title)
		self.setTitle(title)
		self.menu_title = title
		self["thistory"] = StaticText(t_history.thistory)
		history_len = len(t_history.thistory)
		self["title0"] = StaticText("")
		self["title1"] = StaticText("")
		self["title2"] = StaticText("")
		if history_len < 13:
			self["title0"] = StaticText(title)
		elif history_len < 21:
			self["title0"] = StaticText("")
			self["title1"] = StaticText(title)
		else:
			self["title0"] = StaticText("")
			self["title1"] = StaticText("")
			self["title2"] = StaticText(title)
		if t_history.thistory == "":
			t_history.thistory = str(title) + " > "
		else:
			t_history.thistory = t_history.thistory + str(title) + " > "
		if config.usage.menutype.value == "horzanim" and findSkinScreen("Animmain"):
			self["label1"] = StaticText()
			self["label2"] = StaticText()
			self["label3"] = StaticText()
			self["label4"] = StaticText()
			self["label5"] = StaticText()
			self.onShown.append(self.openTestA)
		elif config.usage.menutype.value == "horzicon" and findSkinScreen("Iconmain"):
			self["label1"] = StaticText()
			self["label2"] = StaticText()
			self["label3"] = StaticText()
			self["label4"] = StaticText()
			self["label5"] = StaticText()
			self["label6"] = StaticText()
			self["label1s"] = StaticText()
			self["label2s"] = StaticText()
			self["label3s"] = StaticText()
			self["label4s"] = StaticText()
			self["label5s"] = StaticText()
			self["label6s"] = StaticText()
			self["pointer"] = Pixmap()
			self["pixmap1"] = Pixmap()
			self["pixmap2"] = Pixmap()
			self["pixmap3"] = Pixmap()
			self["pixmap4"] = Pixmap()
			self["pixmap5"] = Pixmap()
			self["pixmap6"] = Pixmap()
			self.onShown.append(self.openTestB)
		self.number = 0
		self.nextNumberTimer = eTimer()
		self.nextNumberTimer.callback.append(self.okbuttonClick)
		if len(self.list) == 1:
			self.onExecBegin.append(self.__onExecBegin)
		if self.layoutFinished not in self.onLayoutFinish:
			self.onLayoutFinish.append(self.layoutFinished)

	def openTestA(self):
		self.session.open(AnimMain, self.list, self.menu_title)
		self.close()

	def openTestB(self):
		self.session.open(IconMain, self.list, self.menu_title)
		self.close()

	def __onExecBegin(self):
		self.onExecBegin.remove(self.__onExecBegin)
		self.okbuttonClick()

	def layoutFinished(self):
		if "menuimage" in self:
			self["menuimage"].instance.setPixmap(self.getMenuEntryImage(self.menuID))

	def showHelp(self):
		if not config.usage.menu_show_numbers.value:
			self.showNumericHelp = not self.showNumericHelp
			self.createMenuList(self.showNumericHelp)

	def createMenuList(self, showNumericHelp=False):
		self["key_blue"].text = _("Edit menu") if config.usage.menu_sort_mode.value == "user" else ""
		self.list = []
		self.menuID = None
		for x in self.parentmenu:  # walk through the actual nodelist
			if not x.tag:
				continue
			if x.tag == "item":
				item_level = int(x.get("level", 0))
				if item_level <= config.usage.setup_level.index:
					self.addItem(self.list, x)
			elif x.tag == "menu":
				item_level = int(x.get("level", 0))
				if item_level <= config.usage.setup_level.index:
					self.addMenu(self.list, x)
			elif x.tag == "id":
				self.menuID = x.get("val")

		if self.menuID:
			# plugins
			for pluginmenu in plugins.getPluginsForMenu(self.menuID):
				# check if a plugin overrides an existing menu
				plugin_menuid = pluginmenu[2]
				for x in self.list:
					if x[2] == plugin_menuid:
						self.list.remove(x)
						break
				self.list.append((pluginmenu[0], boundFunction(pluginmenu[1], self.session, close=self.close), pluginmenu[2], pluginmenu[3] or 50))

		if "user" in config.usage.menu_sort_mode.value and self.menuID == "mainmenu":
			plugin_list = []
			id_list = []
			for pluginmenu in plugins.getPlugins([PluginDescriptor.WHERE_PLUGINMENU, PluginDescriptor.WHERE_EXTENSIONSMENU, PluginDescriptor.WHERE_EVENTINFO]):
				pluginmenu.id = (pluginmenu.name.lower()).replace(" ", "_")
				if pluginmenu.id not in id_list:
					id_list.append(pluginmenu.id)
					plugin_list.append((pluginmenu.name, boundFunction(pluginmenu.__call__, self.session), pluginmenu.id, 200))

		if self.menuID is not None and "user" in config.usage.menu_sort_mode.value:
			self.sub_menu_sort = NoSave(ConfigDictionarySet())
			self.sub_menu_sort.value = config.usage.menu_sort_weight.getConfigValue(self.menuID, "submenu") or {}
			idx = 0
			for x in self.list:
				entry = list(self.list.pop(idx))
				m_weight = self.sub_menu_sort.getConfigValue(entry[2], "sort") or entry[3]
				entry.append(m_weight)
				self.list.insert(idx, tuple(entry))
				self.sub_menu_sort.changeConfigValue(entry[2], "sort", m_weight)
				idx += 1
			self.full_list = list(self.list)

		if config.usage.menu_sort_mode.value == "a_z":
			# Sort by Name
			self.list.sort(key=self.sortByName)
		elif "user" in config.usage.menu_sort_mode.value:
			self.hide_show_entries()
		else:
			# Sort by Weight
			self.list.sort(key=lambda x: int(x[3]))

		if config.usage.menu_show_numbers.value or showNumericHelp:
			self.list = [(str(x[0] + 1) + " " + x[1][0], x[1][1], x[1][2]) for x in enumerate(self.list)]

		if self.menulength != len(self.list):  # updateList must only be used on a list of the same length. If length is different we call setList.
			self["menu"].setList(self.list)
			self.menulength = len(self.list)
		self["menu"].updateList(self.list)

	def keyNumberGlobal(self, number):
		self.number = self.number * 10 + number
		if self.number and self.number <= len(self["menu"].list):
			if number * 10 > len(self["menu"].list) or self.number >= 10:
				self.okbuttonClick()
			else:
				self.nextNumberTimer.start(1500, True)
		else:
			self.resetNumberKey()

	def resetNumberKey(self):
		self.nextNumberTimer.stop()
		self.number = 0

	def closeNonRecursive(self):
		self.resetNumberKey()
		self.close(False)

	def closeRecursive(self):
		self.resetNumberKey()
		self.close(True)

	def createSummary(self):
		if config.usage.menutype.value == "standard":
			return MenuSummary

	def isProtected(self):
		if config.ParentalControl.setuppinactive.value:
			if config.ParentalControl.config_sections.main_menu.value and not (hasattr(self.session, "infobar") and self.session.infobar is None):
				return self.menuID == "mainmenu"
			elif config.ParentalControl.config_sections.configuration.value and self.menuID == "setup":
				return True
			elif config.ParentalControl.config_sections.timer_menu.value and self.menuID == "timermenu":
				return True
			elif config.ParentalControl.config_sections.standby_menu.value and self.menuID == "shutdown":
				return True

	def keyBlue(self):
		if "user" in config.usage.menu_sort_mode.value:
			self.session.openWithCallback(self.menuSortCallBack, MenuSort, self.parentmenu)
		else:
			return 0

	def menuSortCallBack(self, key=False):
		self.createMenuList()

	def keyCancel(self):
		self.closeNonRecursive()

	def hide_show_entries(self):
		self.list = []
		for entry in self.full_list:
			if not self.sub_menu_sort.getConfigValue(entry[2], "hidden"):
				self.list.append(entry)
		if not self.list:
			self.list.append(("", None, "dummy", "10", 10))
		self.list.sort(key=lambda listweight: int(listweight[4]))


class MenuSort(Menu):
	def __init__(self, session, parentmenu):
		self.somethingChanged = False
		Menu.__init__(self, session, parentmenu)
		self.skinName = "MenuSort"
		self["key_red"] = StaticText(_("Exit"))
		self["key_green"] = StaticText(_("Save changes"))
		self["key_yellow"] = StaticText(_("Toggle show/hide"))
		self["key_blue"] = StaticText(_("Reset order (All)"))
		self["menu"].onSelectionChanged.append(self.selectionChanged)

		self["MoveActions"] = ActionMap(["DirectionActionsMenuSort", "ColorActions"], {
			"moveUp": boundFunction(self.moveChoosen, -1),
			"moveDown": boundFunction(self.moveChoosen, +1),
			"red": self.closeMenuSort,
			"green": self.keySave,
			"yellow": self.keyToggleShowHide,
			"blue": self.resetSortOrder,
		}, -1)
		self.onLayoutFinish.append(self.selectionChanged)

	def isProtected(self):
		return config.ParentalControl.setuppinactive.value and config.ParentalControl.config_sections.menu_sort.value

	def resetSortOrder(self, key=None):
		config.usage.menu_sort_weight.value = {"mainmenu": {"submenu": {}}}
		config.usage.menu_sort_weight.save()
		self.createMenuList()

	def hide_show_entries(self):
		self.list = list(self.full_list)
		if not self.list:
			self.list.append(("", None, "dummy", "10", 10))
		self.list.sort(key=lambda listweight: int(listweight[4]))

	def selectionChanged(self):
		selection = self["menu"].getCurrent() and len(self["menu"].getCurrent()) > 2 and self["menu"].getCurrent()[2] or ""
		if self.sub_menu_sort.getConfigValue(selection, "hidden"):
			self["key_yellow"].setText(_("Show"))
		else:
			self["key_yellow"].setText(_("Hide"))

	def keySave(self):
		if self.somethingChanged:
			i = 10
			idx = 0
			for x in self.list:
				self.sub_menu_sort.changeConfigValue(x[2], "sort", i)
				if len(x) >= 7:
					entry = list(x)
					entry[6] = i
					entry = tuple(entry)
					self.list.pop(idx)
					self.list.insert(idx, entry)
				i += 10
				idx += 1
			config.usage.menu_sort_weight.changeConfigValue(self.menuID, "submenu", self.sub_menu_sort.value)
			config.usage.menu_sort_weight.save()
		self.close()

	def closeNonRecursive(self):
		self.closeMenuSort()

	def closeRecursive(self):
		self.closeMenuSort()

	def closeMenuSort(self):
		if self.somethingChanged:
			self.session.openWithCallback(self.cancelConfirm, MessageBox, _("Really close without saving settings?"))
		else:
			self.close()

	def cancelConfirm(self, result):
		if result:
			config.usage.menu_sort_weight.cancel()
			self.close()

	def okbuttonClick(self):
		self.keyToggleShowHide()

	def keyToggleShowHide(self):
		self.somethingChanged = True
		selection = self["menu"].getCurrent()[2]
		if self.sub_menu_sort.getConfigValue(selection, "hidden"):
			self.sub_menu_sort.removeConfigValue(selection, "hidden")
			self["key_yellow"].setText(_("Hide"))
		else:
			self.sub_menu_sort.changeConfigValue(selection, "hidden", 1)
			self["key_yellow"].setText(_("Show"))

	def moveChoosen(self, direction):
		self.somethingChanged = True
		currentIndex = self["menu"].getSelectedIndex()
		swapIndex = (currentIndex + direction) % len(self["menu"].list)
		self["menu"].list[currentIndex], self["menu"].list[swapIndex] = self["menu"].list[swapIndex], self["menu"].list[currentIndex]
		self["menu"].updateList(self["menu"].list)
		if direction > 0:
			self["menu"].down()
		else:
			self["menu"].up()


class AnimMain(MenuFade, Screen):
	def __init__(self, session, tlist, menuTitle):
		Screen.__init__(self, session)
		self.initMenuFade()
		self.skinName = "Animmain"
		self.tlist = tlist
		ipage = 1
		nopic = len(tlist)
		self.pos = []
		self.index = 0
		title = menuTitle
		self["title"] = Button(title)
		tlist = []
		self["label1"] = StaticText()
		self["label2"] = StaticText()
		self["label3"] = StaticText()
		self["label4"] = StaticText()
		self["label5"] = StaticText()
		self["red"] = Button(_("Exit"))
		self["green"] = Button(_("Select"))
		self["yellow"] = Button(_("Config"))
		self["actions"] = NumberActionMap(["OkCancelActions", "MenuActions", "NavigationActions", "NumberActions", "ColorActions"], {
			"ok": self.okbuttonClick,
			"cancel": self.closeNonRecursive,
			"left": self.key_left,
			"right": self.key_right,
			"up": self.key_up,
			"down": self.key_down,
			"red": self.cancel,
			"green": self.okbuttonClick,
			"yellow": self.key_menu,
			"menu": self.closeRecursive,
			"1": self.keyNumberGlobal,
			"2": self.keyNumberGlobal,
			"3": self.keyNumberGlobal,
			"4": self.keyNumberGlobal,
			"5": self.keyNumberGlobal,
			"6": self.keyNumberGlobal,
			"7": self.keyNumberGlobal,
			"8": self.keyNumberGlobal,
			"9": self.keyNumberGlobal
		})
		nop = len(self.tlist)
		self.nop = nop
		nh = 1
		if nop == 1:
			nh = 1
		elif nop == 2:
			nh = 2
		elif nop == 3:
			nh = 2
		elif nop == 4:
			nh = 3
		elif nop == 5:
			nh = 3
		else:
			nh = int(float(nop) / 2)
		self.index = nh
		i = 0
		self.onShown.append(self.openTest)

	def key_menu(self):
		pass

	def cancel(self):
		self.close()

	def paintFrame(self):
		pass

	def openTest(self):
		i = self.index
		if i - 3 > -1:
			name1 = MenuEntryName(self.tlist[i - 3][0])
		else:
			name1 = " "
		if i - 2 > -1:
			name2 = MenuEntryName(self.tlist[i - 2][0])
		else:
			name2 = " "
		name3 = MenuEntryName(self.tlist[i - 1][0])
		if i < self.nop:
			name4 = MenuEntryName(self.tlist[i][0])
		else:
			name4 = " "
		if i + 1 < self.nop:
			name5 = MenuEntryName(self.tlist[i + 1][0])
		else:
			name5 = " "
		self["label1"].setText(name1)
		self["label2"].setText(name2)
		self["label3"].setText(name3)
		self["label4"].setText(name4)
		self["label5"].setText(name5)

	def key_left(self):
		self.index -= 1
		if self.index < 1:
			self.index = self.nop
		self.openTest()

	def key_right(self):
		self.index += 1
		if self.index > self.nop:
			self.index = 1
		self.openTest()

	def key_up(self):
		self.index = 1 if self.index > 1 else self.nop
		self.openTest()

	def key_down(self):
		self.index = self.nop if self.index < self.nop else 1
		self.openTest()

	def keyNumberGlobal(self, number):
		if number <= self.nop:
			self.index = number
			self.openTest()
			self.okbuttonClick()

	def closeNonRecursive(self):
		self.close(False)

	def closeRecursive(self):
		self.close(True)

	def createSummary(self):
		pass

	def okbuttonClick(self):
		idx = self.index - 1
		selection = self.tlist[idx]
		if selection is not None:
			self.fadeMenuAction(selection[1])


class IconMain(MenuFade, Screen):
	def __init__(self, session, tlist, menuTitle):
		Screen.__init__(self, session)
		self.initMenuFade()
		self.skinName = "Iconmain"
		self.tlist = tlist
		ipage = 1
		list = []
		nopic = len(self.tlist)
		self.pos = []
		self.ipage = 1
		self.index = 0
		title = menuTitle
		self["title"] = Button(title)
		self.icons = []
		self.indx = []
		n1 = len(tlist)
		self.picnum = n1
		tlist = []
		self["label1"] = StaticText()
		self["label2"] = StaticText()
		self["label3"] = StaticText()
		self["label4"] = StaticText()
		self["label5"] = StaticText()
		self["label6"] = StaticText()
		self["label1s"] = StaticText()
		self["label2s"] = StaticText()
		self["label3s"] = StaticText()
		self["label4s"] = StaticText()
		self["label5s"] = StaticText()
		self["label6s"] = StaticText()
		self["pointer"] = Pixmap()
		self["pixmap1"] = Pixmap()
		self["pixmap2"] = Pixmap()
		self["pixmap3"] = Pixmap()
		self["pixmap4"] = Pixmap()
		self["pixmap5"] = Pixmap()
		self["pixmap6"] = Pixmap()
		self["red"] = Button(_("Exit"))
		self["green"] = Button(_("Select"))
		self["yellow"] = Button(_("Config"))
		self["actions"] = NumberActionMap(["OkCancelActions", "MenuActions", "NavigationActions", "NumberActions", "ColorActions"], {
			"ok": self.okbuttonClick,
			"cancel": self.closeNonRecursive,
			"left": self.key_left,
			"right": self.key_right,
			"up": self.key_up,
			"down": self.key_down,
			"red": self.cancel,
			"green": self.okbuttonClick,
			"yellow": self.key_menu,
			"menu": self.closeRecursive,
			"1": self.keyNumberGlobal,
			"2": self.keyNumberGlobal,
			"3": self.keyNumberGlobal,
			"4": self.keyNumberGlobal,
			"5": self.keyNumberGlobal,
			"6": self.keyNumberGlobal,
			"7": self.keyNumberGlobal,
			"8": self.keyNumberGlobal,
			"9": self.keyNumberGlobal
		})
		self.index = 0
		i = 0
		self.maxentry = 29
		self.istart = 0
		i = 0
		self.onShown.append(self.openTest)

	def key_menu(self):
		pass

	def cancel(self):
		self.close()

	def paintFrame(self):
		pass

	def openTest(self):
		if self.ipage == 1:
			ii = 0
		elif self.ipage == 2:
			ii = 6
		elif self.ipage == 3:
			ii = 12
		elif self.ipage == 4:
			ii = 18
		elif self.ipage == 5:
			ii = 24
		dxml = config.skin.primary_skin.value
		dskin = dxml.split("/")
		j = 0
		i = ii
		while j < 6:
			j = j + 1
			if i > self.picnum - 1:
				icon = dskin[0] + "/blank.png"
				name = ""
			else:
				name = self.tlist[i][0]
			name = MenuEntryName(name)
			if j == self.index + 1:
				self["label" + str(j)].setText(" ")
				self["label" + str(j) + "s"].setText(name)
			else:
				self["label" + str(j)].setText(name)
				self["label" + str(j) + "s"].setText(" ")
			i = i + 1
		j = 0
		i = ii
		while j < 6:
			j = j + 1
			itot = (self.ipage - 1) * 6 + j
			if itot > self.picnum:
				if not default_skin():
					icon = "/usr/share/enigma2/" + dskin[0] + "/blank.png"
				else:
					icon = "/usr/share/enigma2/skin_default/buttons/blank.png"
			else:
				if not default_skin():
					icon = "/usr/share/enigma2/" + dskin[0] + "/buttons/icon1.png"
				else:
					icon = "/usr/share/enigma2/skin_default/buttons/icon1.png"
			pic = icon
			self["pixmap" + str(j)].instance.setPixmapFromFile(pic)
			i = i + 1
		if self.picnum > 6:
			try:
				dpointer = "/usr/share/enigma2/" + dskin[0] + "/pointer.png"
				self["pointer"].instance.setPixmapFromFile(dpointer)
			except:
				dpointer = "/usr/share/enigma2/skin_default/pointer.png"
				self["pointer"].instance.setPixmapFromFile(dpointer)
		else:
			try:
				dpointer = "/usr/share/enigma2/" + dskin[0] + "/blank.png"
				self["pointer"].instance.setPixmapFromFile(dpointer)
			except:
				dpointer = "/usr/share/enigma2/skin_default/blank.png"
				self["pointer"].instance.setPixmapFromFile(dpointer)

	def key_left(self):
		self.index -= 1
		if self.index < 0:
			self.key_up(True)
		else:
			self.openTest()

	def key_right(self):
		self.index += 1
		inum = self.picnum - 1 - (self.ipage - 1) * 6
		if self.index > inum or self.index > 5:
			self.key_down()
		else:
			self.openTest()

	def key_up(self, focusLastPic=False):
		self.ipage = self.ipage - 1
		if self.ipage < 1 and 7 > self.picnum > 0:
			self.ipage = 1
			focusLastPic = focusLastPic or self.index == 0
		elif self.ipage < 1 and 13 > self.picnum > 6:
			self.ipage = 2
		elif self.ipage < 1 and 19 > self.picnum > 12:
			self.ipage = 3
		elif self.ipage < 1 and 25 > self.picnum > 18:
			self.ipage = 4
		elif self.ipage < 1 and 31 > self.picnum > 24:
			self.ipage = 5
		if focusLastPic:
			inum = self.picnum - 1 - (self.ipage - 1) * 6
			self.index = inum if inum < 5 else 5
		else:
			self.index = 0
		self.openTest()

	def key_down(self, focusLastPic=False):
		self.ipage = self.ipage + 1
		if self.ipage == 2 and 7 > self.picnum > 0:
			self.ipage = 1
			focusLastPic = focusLastPic or self.index < self.picnum - 1 - (self.ipage - 1) * 6
		elif self.ipage == 3 and 13 > self.picnum > 6:
			self.ipage = 1
		elif self.ipage == 4 and 19 > self.picnum > 12:
			self.ipage = 1
		elif self.ipage == 5 and 25 > self.picnum > 18:
			self.ipage = 1
		elif self.ipage == 6 and 31 > self.picnum > 24:
			self.ipage = 1
		if focusLastPic:
			inum = self.picnum - 1 - (self.ipage - 1) * 6
			self.index = inum if inum < 5 else 5
		else:
			self.index = 0
		self.openTest()

	def keyNumberGlobal(self, number):
		if number == 7:
			self.key_up()
		elif number == 8:
			self.closeNonRecursive()
		elif number == 9:
			self.key_down()
		else:
			number -= 1
			if number <= self.picnum - 1 - (self.ipage - 1) * 6:
				self.index = number
				self.openTest()
				self.okbuttonClick()

	def closeNonRecursive(self):
		self.close(False)

	def closeRecursive(self):
		self.close(True)

	def createSummary(self):
		pass

	def okbuttonClick(self):
		if self.ipage == 1:
			idx = self.index
		elif self.ipage == 2:
			idx = self.index + 6
		elif self.ipage == 3:
			idx = self.index + 12
		elif self.ipage == 4:
			idx = self.index + 18
		elif self.ipage == 5:
			idx = self.index + 24
		if idx > self.picnum - 1:
			return
		if idx is None:
			return
		selection = self.tlist[idx]
		if selection is not None:
			self.fadeMenuAction(selection[1])


class MainMenu(Menu):
	# add file load functions for the xml-file
	def __init__(self, *x):
		self.skinName = "Menu"
		Menu.__init__(self, *x)
