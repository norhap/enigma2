from os.path import isdir, join
from os import scandir
from re import sub
from Components.Renderer.Renderer import Renderer
from enigma import ePixmap, eServiceCenter, eServiceReference, getDesktop, iServiceInformation
import NavigationInstance
from Tools.Alternatives import GetWithAlternative
from Tools.Directories import pathExists, SCOPE_GUISKIN, resolveFilename, sanitizeFilename
from Tools.LoadPixmap import LoadPixmap
from Components.Harddisk import harddiskmanager
from ServiceReference import ServiceReference


class PiconLocator:
	def __init__(self, piconDirectories=None):
		harddiskmanager.on_partition_list_change.append(self.__onPartitionChange)
		self.piconDirectories = piconDirectories or ("picon",)
		self.activePiconPath = None
		self.searchPaths = []
		for mp in ('/usr/share/enigma2/', '/'):
			self.__onMountpointAdded(mp)
		for part in harddiskmanager.getMountedPartitions():
			self.__onMountpointAdded(part.mountpoint)

	def __onMountpointAdded(self, mountpoint):
		try:
			for directory in self.piconDirectories:
				path = join(mountpoint, directory) + '/'
				if isdir(path) and path not in self.searchPaths:
					with scandir(path) as entries:
						if any(entry.name.endswith(('.png', '.svg')) for entry in entries):
							print("[Picon] adding path:", path)
							self.searchPaths.append(path)
		except:
			pass

	def __onMountpointRemoved(self, mountpoint):
		for directory in self.piconDirectories:
			path = join(mountpoint, directory) + '/'
			if self.activePiconPath == path:
				self.activePiconPath = None
			try:
				self.searchPaths.remove(path)
				print("[Picon] removed path:", path)
			except:
				pass

	def __onPartitionChange(self, why, part):
		if why == 'add':
			self.__onMountpointAdded(part.mountpoint)
		elif why == 'remove':
			self.__onMountpointRemoved(part.mountpoint)

	def findPicon(self, serviceName):
		if self.activePiconPath is not None and not isdir(self.activePiconPath):
			self.activePiconPath = None
		if self.activePiconPath is not None:
			for ext in ('.png', '.svg'):
				pngname = self.activePiconPath + serviceName + ext
				if pathExists(pngname):
					return pngname
		else:
			for path in self.searchPaths:
				for ext in ('.png', '.svg'):
					pngname = path + serviceName + ext
					if pathExists(pngname):
						self.activePiconPath = path
						return pngname
		return ""

	def addSearchPath(self, value):
		if pathExists(value):
			if not value.endswith('/'):
				value += '/'
			if not value.startswith('/media/net') and not value.startswith('/media/autofs') and value not in self.searchPaths:
				self.searchPaths.append(value)

	def getPiconName(self, serviceName):
		# remove the path and name fields, and replace ':' by '_'
		fields = GetWithAlternative(serviceName).split(':', 10)[:10]
		if not fields or len(fields) < 10:
			return ""
		pngname = self.findPicon('_'.join(fields))
		if not pngname and not fields[6].endswith("0000"):
			# remove "sub-network" from namespace
			fields[6] = fields[6][:-4] + "0000"
			pngname = self.findPicon('_'.join(fields))
		if not pngname and fields[0] != '1':
			# fallback to 1 for IPTV streams
			fields[0] = '1'
			pngname = self.findPicon('_'.join(fields))
		if not pngname and fields[2] != '2':
			# fallback to 1 for TV services with non-standard service types
			fields[2] = '1'
			pngname = self.findPicon('_'.join(fields))
		if not pngname:  # picon by channel name
			if (sName := ServiceReference(serviceName).getServiceName().replace('\x80', '').replace('\x86', '').replace('\x87', '')) and "SID 0x" not in sName and (utf8Name := sanitizeFilename(sName).lower()) and utf8Name != "__":  # avoid lookups on zero length service names
				legacyName = sub("[^a-z0-9]", "", utf8Name.replace("&", "and").replace("+", "plus").replace("*", "star"))  # legacy ascii service name picons
				pngname = self.findPicon(utf8Name) or legacyName and self.findPicon(legacyName) or self.findPicon(sub(r"(fhd|uhd|hd|sd|4k)$", "", utf8Name).strip()) or legacyName and self.findPicon(sub(r"(fhd|uhd|hd|sd|4k)$", "", legacyName).strip())
		if not pngname:  # picon default channelslist movieselection etc..
			if resolveFilename(SCOPE_GUISKIN, 'picon_default.png'):
				pngname = resolveFilename(SCOPE_GUISKIN, 'picon_default.png')
		return pngname

	def getDABImage(self, serviceName):
		ref = eServiceReference(serviceName or "")
		if ref.type != eServiceReference.idServiceDAB or NavigationInstance.instance is None:
			return ""
		playingRef = NavigationInstance.instance.getCurrentlyPlayingServiceReference()
		if not playingRef or playingRef.toString().split(":", 10)[:10] != ref.toString().split(":", 10)[:10]:
			return ""
		service = NavigationInstance.instance.getCurrentService()
		info = service and service.info()
		image = info and info.getInfoString(iServiceInformation.sTagImage) or ""
		return image if image and pathExists(image) else ""


piconLocator = None


def initPiconPaths():
	global piconLocator
	piconLocator = PiconLocator()


initPiconPaths()


def getPiconName(serviceName):
	return piconLocator.getPiconName(serviceName)


def getDABCachedImage(serviceName):
	ref = eServiceReference(serviceName or "")
	if ref.type == eServiceReference.idServiceDAB:
		info = eServiceCenter.getInstance().info(ref)
		image = info and info.getInfoString(ref, iServiceInformation.sTagImage) or ""
		if image and pathExists(image):
			return image
	return ""


def getChannelSelectionPiconName(serviceName):
	image = getDABCachedImage(serviceName)
	if image:
		return image
	return getPiconName(serviceName)


def getDABImage(serviceName):
	return piconLocator.getDABImage(serviceName)


def getDefaultPiconPath():
	if piconLocator.activePiconPath:
		if isdir(piconLocator.activePiconPath):
			return piconLocator.activePiconPath
		piconLocator.activePiconPath = None
	paths = [path for path in piconLocator.searchPaths if isdir(path)]
	if len(paths) == 1:
		return paths[0]

	bestPath, bestCount = None, -1
	for path in paths:
		try:
			with scandir(path) as entries:
				count = sum(1 for entry in entries if entry.name.endswith((".png", ".svg")))
		except OSError as error:
			print(f"[Picon] Unable to scan '{path}': {error}")
			continue
		if count > bestCount:
			bestPath, bestCount = path, count
	return bestPath


class Picon(Renderer):
	def __init__(self):
		Renderer.__init__(self)
		self.pngname = None
		self.dabLogoFirst = False
		self.defaultpngname = resolveFilename(SCOPE_GUISKIN, "picon_default.png")

	def applySkin(self, desktop, parent):
		attribs = self.skinAttributes[:]
		for (attrib, value) in self.skinAttributes:
			if attrib == "path":
				piconLocator.addSearchPath(value)
				attribs.remove((attrib, value))
			elif attrib == "dabLogoFirst":
				self.dabLogoFirst = value == "1"
				attribs.remove((attrib, value))
		self.skinAttributes = attribs
		rc = Renderer.applySkin(self, desktop, parent)
		self.changed((self.CHANGED_DEFAULT,))
		return rc

	GUI_WIDGET = ePixmap

	def changed(self, what):
		if self.instance:
			if what[0] in (self.CHANGED_DEFAULT, self.CHANGED_ALL, self.CHANGED_SPECIFIC):
				dabImage = (piconLocator.getDABImage(self.source.text) or getDABCachedImage(self.source.text)) if self.dabLogoFirst else ""
				pngname = dabImage or piconLocator.getPiconName(self.source.text)
				if not dabImage and (not pngname or pngname == self.defaultpngname):
					dabImage = piconLocator.getDABImage(self.source.text) or getDABCachedImage(self.source.text)
					pngname = dabImage or pngname
				if not pathExists(pngname):  # no picon for service found
					pngname = self.defaultpngname
				if self.pngname != pngname or dabImage and pngname == dabImage:
					if pngname:
						self.instance.setScale(1)
						if dabImage and pngname == dabImage:
							pixmap = LoadPixmap(pngname, desktop=getDesktop(0), cached=False, autoDetect=True)
							if pixmap is None:
								print(f"[Picon] Unable to decode DAB logo '{pngname}'.")
								self.pngname = None
								self.instance.hide()
								return
							self.instance.setPixmap(pixmap)
						else:
							self.instance.setPixmapFromFile(pngname)
						self.instance.show()
					else:
						self.instance.hide()
					self.pngname = pngname
			elif what[0] == self.CHANGED_CLEAR:
				self.pngname = None
				self.instance.hide()
