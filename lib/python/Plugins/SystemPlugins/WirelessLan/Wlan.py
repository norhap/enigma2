import re
from os import path as os_path
from threading import Lock

from wifi.scan import Cell
from twisted.internet.threads import deferToThread

from enigma import eConsoleAppContainer

from Components.config import config, ConfigYesNo, NoSave, ConfigSubsection, ConfigText, ConfigSelection, ConfigPassword
from Components.Console import Console
from Components.Network import iNetwork

modelist = ["WPA/WPA2", "WPA2", "WPA", "WEP", "Unencrypted"]

weplist = ["ASCII", "HEX"]

wirelessScanLock = Lock()


def scanWirelessNetworks(iface, timeout=None):
	with wirelessScanLock:
		return list(Cell.all(iface) if timeout is None else Cell.all(iface, timeout))


config.plugins.wlan = ConfigSubsection()
config.plugins.wlan.essid = NoSave(ConfigText(default="", fixed_size=False))
config.plugins.wlan.hiddenessid = NoSave(ConfigYesNo(default=False))
config.plugins.wlan.encryption = NoSave(ConfigSelection(modelist, default="WPA2"))
config.plugins.wlan.wepkeytype = NoSave(ConfigSelection(weplist, default="ASCII"))
config.plugins.wlan.psk = NoSave(ConfigPassword(default="", fixed_size=False))


def existBcmWifi(iface):
	return os_path.exists("/tmp/bcm/" + iface)


def getWlConfName(iface):
	return "/etc/wl.conf.%s" % iface


def getWlanConfigName(iface):
	driver = iNetwork.detectWlanModule(iface)
	if driver == 'brcm-wl':
		return '/etc/wl.conf.' + iface
	return '/etc/wpa_supplicant.' + iface + '.conf'


class Wlan:
	def __init__(self, iface=None):
		self.iface = iface
		self.oldInterfaceState = None
		self.scanConsole = Console()
		self.scanPreparing = False
		self.scanStopping = False
		self.scanStopPending = False
		self.scanPrepared = False
		self.scanBcmStarted = False
		self.scanIface = None
		self.scanStopCallbacks = []

		a = ''
		b = ''
		for i in range(0, 255):
			a += chr(i)
			if i < 32 or i > 127:
				b += ' '
			else:
				b += chr(i)
		self.asciitrans = str.maketrans(a, b)

	def asciify(self, str):
		return str.translate(self.asciitrans)

	def getWirelessInterfaces(self):
		device = re.compile('[a-z]{2,}[0-9]*:')
		ifnames = []

		fp = open('/proc/net/wireless', 'r')
		for line in fp:
			try:
				ifnames.append(device.search(line).group()[:-1])
			except AttributeError:
				pass

		return ifnames

	def setInterface(self, iface=None):
		if self.scanIface is not None and iface != self.scanIface:
			self.stopGetNetworkListForInterface(self.scanIface)
		self.iface = iface

	def getInterface(self):
		return self.iface

	def getNetworkList(self):
		if self.scanPreparing or self.scanStopping:
			return {}
		if self.oldInterfaceState is None:
			self.oldInterfaceState = iNetwork.getAdapterAttribute(self.iface, "up")
			if self.oldInterfaceState is None:
				print("[Wlan] Cannot determine interface state for %s" % self.iface)
				return {}
			self.scanIface = self.iface
		if self.oldInterfaceState is False:
			if not self.scanPrepared:
				commands = [("ifconfig", "ifconfig", self.iface, "up")]
				if existBcmWifi(self.iface):
					commands.append(("wl", "wl", "up"))
				self.scanPreparing = True
				self.scanConsole.eBatch(commands, self.scanPrepareFinished, self.iface, withResults=True)
				return {}
		elif existBcmWifi(self.iface):  # Wizard config.misc.firstrun.value is active from enigma2.sh and driver BcmWifi "wlan3".
			eConsoleAppContainer().execute("wl up")
		aps = {}
		try:
			scanresults = list(Cell.all(self.iface, 5))
			print("[Wlan] Scan results = %s" % scanresults)
		except:
			scanresults = None
			print("[Wlan] No wireless networks could be found")
		if scanresults:
			for i in range(len(scanresults)):
				bssid = scanresults[i].ssid
				aps[bssid] = {
					'active': True,
					'bssid': scanresults[i].ssid,
					'essid': scanresults[i].ssid,
					'channel': scanresults[i].channel,
					'encrypted': scanresults[i].encrypted,
					'encryption_type': scanresults[i].encryption_type if scanresults[i].encrypted else "n/a",
					'iface': self.iface,
					'maxrate': scanresults[i].bitrates,
					'mode': scanresults[i].mode,
					'quality': scanresults[i].quality,
					'signal': scanresults[i].signal,
					'frequency': scanresults[i].frequency,
					'frequency_norm': scanresults[i].frequency_norm,
					'address': scanresults[i].address,
					'noise': scanresults[i].noise,
					'pairwise_ciphers': scanresults[i].pairwise_ciphers,
					'authentication_suites': scanresults[i].authentication_suites,
				}
		print("[Wlan] apsresults1 = %s" % aps)
		return aps

	def scanPrepareFinished(self, iface, results):
		self.scanPreparing = False
		self.scanPrepared = results[0][1] == 0
		self.scanBcmStarted = len(results) > 1 and results[1][1] == 0
		if self.scanPrepared:
			iNetwork.setAdapterAttribute(iface, "up", True)
		if any(retval != 0 for command, retval in results):
			print("[Wlan] Unable to prepare %s for scanning: %s" % (iface, results))
			self.scanStopPending = True
		if self.scanStopPending:
			self.stopGetNetworkListForInterface(iface)

	def stopGetNetworkList(self, callback=None):
		if callback is not None:
			self.scanStopCallbacks.append(callback)
		self.stopGetNetworkListForInterface(self.scanIface)

	def stopGetNetworkListForInterface(self, iface):
		if self.scanPreparing:
			self.scanStopPending = True
			return
		if self.scanStopping:
			return
		self.scanStopPending = False
		if self.oldInterfaceState is False and (self.scanPrepared or self.scanBcmStarted):
			commands = [("ifconfig", "ifconfig", iface, "down")]
			if existBcmWifi(iface):
				commands.append(("wl", "wl", "down"))
			self.scanStopping = True
			self.scanConsole.eBatch(commands, self.scanStopFinished, iface, withResults=True)
		else:
			self.oldInterfaceState = None
			self.scanPrepared = False
			self.scanBcmStarted = False
			self.scanIface = None
			self.notifyScanStopped(True)

	def scanStopFinished(self, iface, results):
		self.scanStopping = False
		if results[0][1] == 0:
			iNetwork.setAdapterAttribute(iface, "up", False)
		if any(retval != 0 for command, retval in results):
			print("[Wlan] Unable to restore %s after scanning: %s" % (iface, results))
		self.oldInterfaceState = None
		self.scanPrepared = False
		self.scanBcmStarted = False
		self.scanIface = None
		self.notifyScanStopped(all(retval == 0 for command, retval in results))

	def notifyScanStopped(self, success):
		callbacks, self.scanStopCallbacks = self.scanStopCallbacks, []
		for callback in callbacks:
			callback(success)


iWlan = Wlan()


class wpaSupplicant:
	def __init__(self):
		pass

	def writeBcmWifiConfig(self, iface, essid, encryption, psk):
		contents = ""
		contents += "ssid=" + essid + "\n"
		contents += "method=" + encryption + "\n"
		contents += "key=" + psk + "\n"
		print("[Wlan] Content = \n" + contents)

		fd = open(getWlConfName(iface), "w")
		fd.write(contents)
		fd.close()

	def loadBcmWifiConfig(self, iface):
		wsconf = {}
		wsconf["ssid"] = ""
		wsconf["hiddenessid"] = False  # not used
		wsconf["encryption"] = "WPA2"
		wsconf["wepkeytype"] = "ASCII"  # not used
		wsconf["key"] = ""

		configfile = getWlConfName(iface)

		try:
			fd = open(configfile, "r")
			lines = fd.readlines()
			fd.close()

			for line in lines:
				try:
					(key, value) = line.strip().split('=', 1)
				except:
					continue

				if key == 'ssid':
					wsconf["ssid"] = value.strip()
				if key == 'method':
					wsconf["encryption"] = value.strip()
				elif key == 'key':
					wsconf["key"] = value.strip()
				else:
					continue
		except:
			print("[Wlan] Error parsing ", configfile)
			wsconfig = {
				'hiddenessid': False,
				'ssid': "",
				'encryption': "WPA2",
				'wepkeytype': "ASCII",
				'key': "",
			}

		for (k, v) in list(wsconf.items()):
			print("[Wlan] wsconf [%s] %s" % (k, v))

		return wsconf

	def writeConfig(self, iface):
		essid = config.plugins.wlan.essid.value
		hiddenessid = config.plugins.wlan.hiddenessid.value
		encryption = config.plugins.wlan.encryption.value
		wepkeytype = config.plugins.wlan.wepkeytype.value
		psk = config.plugins.wlan.psk.value

		if existBcmWifi(iface):
			self.writeBcmWifiConfig(iface, essid, encryption, psk)
			return

		fp = open(getWlanConfigName(iface), 'w')
		fp.write('#WPA Supplicant Configuration by enigma2\n')
		fp.write('ctrl_interface=/var/run/wpa_supplicant\n')
		fp.write('eapol_version=1\n')
		fp.write('fast_reauth=1\n')
		fp.write('ap_scan=1\n')
		fp.write('network={\n')
		fp.write('\tssid="' + essid + '"\n')
		if hiddenessid:
			fp.write('\tscan_ssid=1\n')
		else:
			fp.write('\tscan_ssid=0\n')
		if encryption in ('WPA', 'WPA2', 'WPA/WPA2'):
			fp.write('\tkey_mgmt=WPA-PSK\n')
			if encryption == 'WPA':
				fp.write('\tproto=WPA\n')
				fp.write('\tpairwise=TKIP\n')
				fp.write('\tgroup=TKIP\n')
			elif encryption == 'WPA2':
				fp.write('\tproto=RSN\n')
				fp.write('\tpairwise=CCMP\n')
				fp.write('\tgroup=CCMP\n')
			else:
				fp.write('\tproto=WPA RSN\n')
				fp.write('\tpairwise=CCMP TKIP\n')
				fp.write('\tgroup=CCMP TKIP\n')
			fp.write('\tpsk="' + psk + '"\n')
		elif encryption == 'WEP':
			fp.write('\tkey_mgmt=NONE\n')
			if wepkeytype == 'ASCII':
				fp.write('\twep_key0="' + psk + '"\n')
			else:
				fp.write('\twep_key0=' + psk + '\n')
		else:
			fp.write('\tkey_mgmt=NONE\n')
		fp.write('}')
		fp.write('\n')
		fp.close()
		# Console().ePopen('cat ' + getWlanConfigName(iface))

	def loadConfig(self, iface):
		if existBcmWifi(iface):
			return self.loadBcmWifiConfig(iface)

		configfile = getWlanConfigName(iface)
		if not os_path.exists(configfile):
			configfile = '/etc/wpa_supplicant.conf'
		try:
			# parse the wpasupplicant configfile
			print("[Wlan] Parsing configfile: ", configfile)
			fp = open(configfile, 'r')
			supplicant = fp.readlines()
			fp.close()
			essid = None
			encryption = "Unencrypted"

			for s in supplicant:
				split = s.strip().split('=', 1)
				if split[0] == 'scan_ssid':
					if split[1] == '1':
						config.plugins.wlan.hiddenessid.value = True
					else:
						config.plugins.wlan.hiddenessid.value = False

				elif split[0] == 'ssid':
					essid = split[1][1:-1]
					config.plugins.wlan.essid.value = essid

				elif split[0] == 'proto':
					if split[1] == 'WPA':
						mode = 'WPA'
					if split[1] == 'RSN':
						mode = 'WPA2'
					if split[1] in ('WPA RSN', 'WPA WPA2'):
						mode = 'WPA/WPA2'
					encryption = mode

				elif split[0] == 'wep_key0':
					encryption = 'WEP'
					if split[1].startswith('"') and split[1].endswith('"'):
						config.plugins.wlan.wepkeytype.value = 'ASCII'
						config.plugins.wlan.psk.value = split[1][1:-1]
					else:
						config.plugins.wlan.wepkeytype.value = 'HEX'
						config.plugins.wlan.psk.value = split[1]

				elif split[0] == 'psk':
					config.plugins.wlan.psk.value = split[1][1:-1]
				else:
					pass

			config.plugins.wlan.encryption.value = encryption

			wsconfig = {
				'hiddenessid': config.plugins.wlan.hiddenessid.value,
				'ssid': config.plugins.wlan.essid.value,
				'encryption': config.plugins.wlan.encryption.value,
				'wepkeytype': config.plugins.wlan.wepkeytype.value,
				'key': config.plugins.wlan.psk.value,
			}

			for (key, item) in list(wsconfig.items()):
				if item == "None" or item == "":
					if key == 'hiddenessid':
						wsconfig['hiddenessid'] = False
					if key == 'ssid':
						wsconfig['ssid'] = ""
					if key == 'encryption':
						wsconfig['encryption'] = "WPA2"
					if key == 'wepkeytype':
						wsconfig['wepkeytype'] = "ASCII"
					if key == 'key':
						wsconfig['key'] = ""
		except:
			print("[Wlan] Error parsing ", configfile)
			wsconfig = {
				'hiddenessid': False,
				'ssid': "",
				'encryption': "WPA2",
				'wepkeytype': "ASCII",
				'key': "",
			}
		# print("[Wlan] WS-CONFIG-->",wsconfig)
		return wsconfig


class Status:
	def __init__(self):
		self.wlaniface = {}
		self.backupwlaniface = {}
		self.statusCallback = None
		self.WlanConsole = Console()
		self.requestId = 0
		self.pendingRequest = None

	def stopWlanConsole(self):
		self.requestId += 1
		self.pendingRequest = None
		self.statusCallback = None
		if self.WlanConsole:
			print("[Wlan] Killing self.WlanConsole")
			self.WlanConsole.killAll()
			self.WlanConsole = None

	def getDataForInterface(self, iface, callback=None, scan=True):
		if self.pendingRequest == (iface, callback, scan):
			return
		if self.pendingRequest is not None:
			self.stopWlanConsole()
		self.requestId += 1
		requestId = self.requestId
		self.pendingRequest = (iface, callback, scan)
		self.WlanConsole = Console()
		cmd = "iwconfig " + iface
		self.statusCallback = callback
		self.WlanConsole.ePopen(cmd, self.iwconfigFinished, (iface, requestId, scan))

	def iwconfigFinished(self, result, retval, extra_args):
		iface, requestId, scan = extra_args
		if requestId != self.requestId:
			return
		ssid = "off"
		data = {'essid': False, 'frequency': False, 'accesspoint': False, 'bitrate': False, 'encryption': False, 'quality': False, 'signal': False, 'channel': False, 'encryption_type': False, 'frequency': False, 'frequency_norm': False}
		for line in result.splitlines():
			line = line.strip()
			if "ESSID" in line:
				if "off/any" in line:
					ssid = "off"
				else:
					if "Nickname" in line:
						ssid = (line[line.index('ESSID') + 7:line.index('"  Nickname')])
					else:
						ssid = (line[line.index('ESSID') + 7:len(line) - 1])
				if ssid != "off":
					data['essid'] = ssid
			if "Frequency" in line:
				frequency = line[line.index('Frequency') + 10:line.index(' GHz')]
				if frequency:
					data['frequency'] = frequency
			if "Access Point" in line:
				if "Sensitivity" in line:
					ap = line[line.index('Access Point') + 14:line.index('   Sensitivity')]
				else:
					ap = line[line.index('Access Point') + 14:len(line)]
				ap = ap.strip()
				if ap:
					data['accesspoint'] = ap.split()[0]
			if "Bit Rate" in line:
				if "kb" in line:
					br = line[line.index('Bit Rate') + 9:line.index(' kb/s')]
				elif "Gb" in line:
					br = line[line.index('Bit Rate') + 9:line.index(' Gb/s')]
				else:
					br = line[line.index('Bit Rate') + 9:line.index(' Mb/s')]
				if br:
					data['bitrate'] = br
			if "Encryption key" in line:
				if ":off" in line:
					enc = "off"
				elif "Security" in line:
					enc = line[line.index('Encryption key') + 15:line.index('   Security')]
					if enc:
						enc = "on"
				else:
					enc = line[line.index('Encryption key') + 15:len(line)]
					if enc:
						enc = "on"
				if enc:
					data['encryption'] = enc
			if 'Quality' in line:
				if "/100" in line:
					qual = line[line.index('Quality') + 8:line.index('  Signal')]
				else:
					qual = line[line.index('Quality') + 8:line.index('Sig')]
				if qual:
					data['quality'] = qual
			if 'Signal level' in line:
				if "dBm" in line:
					signal = line[line.index('Signal level') + 13:line.index(' dBm')] + " dBm"
				elif "/100" in line:
					if "Noise" in line:
						signal = line[line.index('Signal level') + 13:line.index('  Noise')]
					else:
						signal = line[line.index('Signal level') + 13:len(line)]
				else:
					if "Noise" in line:
						signal = line[line.index('Signal level') + 13:line.index('  Noise')]
					else:
						signal = line[line.index('Signal level') + 13:len(line)]
				if signal:
					data['signal'] = signal
		if scan and ssid and ssid != "off" and ssid != "":
			deferred = deferToThread(scanWirelessNetworks, iface, 5)
			deferred.addCallbacks(self.scanFinished, self.scanFailed, callbackArgs=(iface, ssid, data, requestId), errbackArgs=(iface, ssid, data, requestId))
		else:
			self.scanFinished(None, iface, ssid, data, requestId)

	def scanFailed(self, failure, iface, ssid, data, requestId):
		print("[Wlan] Wireless scan failed for %s: %s" % (iface, failure.getErrorMessage()))
		self.scanFinished(None, iface, ssid, data, requestId)

	def scanFinished(self, scanresults, iface, ssid, data, requestId):
		if requestId != self.requestId:
			return
		if scanresults:
			print("[Wlan] Scan results = %s" % scanresults)
			aps = {}
			for i in range(len(scanresults)):
				bssid = scanresults[i].ssid
				aps[bssid] = {
						'active': True,
						'bssid': scanresults[i].ssid,
						'essid': scanresults[i].ssid,
						'channel': scanresults[i].channel,
						'encrypted': scanresults[i].encrypted,
						'encryption_type': scanresults[i].encryption_type if scanresults[i].encrypted else "n/a",
						'iface': iface,
						'maxrate': scanresults[i].bitrates,
						'mode': scanresults[i].mode,
						'quality': scanresults[i].quality,
						'signal': scanresults[i].signal,
						'frequency': scanresults[i].frequency,
						'frequency_norm': scanresults[i].frequency_norm,
						'address': scanresults[i].address,
						'noise': scanresults[i].noise,
						'pairwise_ciphers': scanresults[i].pairwise_ciphers,
						'authentication_suites': scanresults[i].authentication_suites,
				}
			if ssid in aps:
				# data['bitrate'] = aps[ssid]["maxrate"]
				data['encryption'] = aps[ssid]["encrypted"]
				data['quality'] = aps[ssid]["quality"]
				data['signal'] = aps[ssid]["signal"]
				data['channel'] = aps[ssid]["channel"]
				data['encryption_type'] = aps[ssid]["encryption_type"]
				# data['frequency'] = aps[ssid]["frequency"]
				data['frequency_norm'] = aps[ssid]["frequency_norm"]
			else:
				print("[Wlan] Connected network not found in scan results for %s" % iface)
		print("[Wlan] apsresults2 = %s" % data)
		self.wlaniface[iface] = data
		self.backupwlaniface = self.wlaniface
		self.pendingRequest = None
		if self.WlanConsole:
			if not self.WlanConsole.appContainers:
				print("[Wlan] self.wlaniface after loading:", self.wlaniface)
				if self.statusCallback:
					callback = self.statusCallback
					self.statusCallback = None
					callback(True, self.wlaniface)

	def getAdapterAttribute(self, iface, attribute):
		self.iface = iface
		if self.iface in self.wlaniface:
			if attribute in self.wlaniface[self.iface]:
				return self.wlaniface[self.iface][attribute]
		return None


iStatus = Status()
