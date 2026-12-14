# -*- coding: utf-8 -*-
from enigma import eConsoleAppContainer

from os import listdir, unlink, symlink, remove
from os.path import basename, exists, isdir, isfile, realpath, islink
from ipaddress import IPv6Address
import re
import netifaces as ni
from subprocess import call
from Components.Console import Console
from Components.PluginComponent import plugins
from Plugins.Plugin import PluginDescriptor
from Components.config import config
from Components.SystemInfo import BoxInfo
from Tools.Directories import fileContains, fileWriteLines

MODULE_NAME = __name__.split(".")[-1]


class Network:
	def __init__(self):
		self.networkConfigFile = "/etc/network/interfaces"
		self.ifaces = {}
		self.configuredNetworkAdapters = []
		self.NetworkState = 0
		self.DnsState = 0
		self.nameservers = []
		self.ethtool_bin = "/usr/sbin/ethtool"
		self.ip_bin = "/sbin/ip"
		self.resolvFile = "/etc/resolv.conf"
		self.varResolvFile = "/var/run/resolv.conf"
		self.ifconfig_bin = "/sbin/ifconfig"
		self.ifdown_bin = "/sbin/ifdown"
		self.ifup_bin = "/sbin/ifup"
		self.ping_bin = "/bin/ping"
		self.nslookup_bin = "/usr/bin/nslookup"
		self.avahi_daemon = "/etc/init.d/avahi-daemon"
		self.networking_initd = "/etc/init.d/networking"
		self.console = Console()
		self.linkConsole = Console()
		self.restartConsole = Console()
		self.deactivateInterfaceConsole = Console()
		self.activateInterfaceConsole = Console()
		self.resetNetworkConsole = Console()
		self.dnsConsole = Console()
		self.pingConsole = Console()
		self.config_ready = None
		self.friendlyNames = {}
		self.lan_interfaces = []
		self.wlan_interfaces = []
		self.remoteRootFS = None
		self.getInterfaces()

	def onRemoteRootFS(self):
		if self.remoteRootFS is None:
			from Components import Harddisk
			for parts in Harddisk.getProcMounts():
				if parts[1] == '/' and parts[2] == 'nfs':
					self.remoteRootFS = True
					break
			else:
				self.remoteRootFS = False
		return self.remoteRootFS

	def isBlacklisted(self, iface):
		return iface in ('lo', 'wifi0', 'wmaster0', 'sit0', 'tun0', 'wg0', 'sys0', 'p2p0', 'tap0', 'tunl0', 'ip6tnl0', 'ip_vti0', 'ip6_vti0')

	def getInterfaces(self, callback=None):
		self.configuredInterfaces = []
		devices = self.getInstalledAdapters()
		for device in list(self.ifaces):
			if device not in devices:
				del self.ifaces[device]
		for device in devices:
			self.getAddrInet(device, None)
		if not devices:
			self.config_ready = True
			self.msgPlugins()
		if callback is not None:
			callback(bool(devices))

	# helper function
	def regExpMatch(self, pattern, string):
		if string is None:
			return None
		try:
			return pattern.search(string).group()
		except AttributeError:
			return None

	# helper function to convert ips from a sring to a list of ints
	def convertIP(self, ip):
		return [int(n) for n in ip.split('.')]

	def getAddrInet(self, iface, callback):
		data = {'up': False, 'dhcp': True, 'preup': False, 'predown': False,
			'ip': [0, 0, 0, 0], 'netmask': [0, 0, 0, 0], 'gateway': [0, 0, 0, 0]}
		try:
			print("[Network] Read /sys/class/net/%s/flags" % iface)
			with open('/sys/class/net/%s/flags' % iface) as flags:
				data['up'] = int(flags.read().strip(), 16) & 1 == 1
			self.configuredInterfaces.append(iface)
		except (OSError, ValueError) as err:
			print("[Network] Unable to read interface flags for %s: %s" % (iface, err))
		try:
			nit = ni.ifaddresses(iface)
			ipv4 = (nit.get(ni.AF_INET) or [{}])[0]
			for key, source in (('ip', 'addr'), ('netmask', 'netmask'), ('bcast', 'broadcast')):
				if source in ipv4:
					data[key] = self.convertIP(ipv4[source])
			if 'addr' in ipv4:
				data['dhcp'] = False
			if ni.AF_LINK in nit and nit[ni.AF_LINK]:
				data['mac'] = nit[ni.AF_LINK][0].get('addr')
		except (OSError, ValueError, IndexError, KeyError) as err:
			print("[Network] Unable to read addresses for %s: %s" % (iface, err))
		try:
			gateway = ni.gateways().get('default', {}).get(ni.AF_INET)
			if gateway and len(gateway) > 1 and gateway[1] == iface:
				data['gateway'] = self.convertIP(gateway[0])
		except (OSError, ValueError, IndexError) as err:
			print("[Network] Unable to read the default gateway: %s" % err)
		try:
			disable_ipv6 = "/proc/sys/net/ipv6/conf/all/disable_ipv6"
			enable_ipv6 = "/etc/enigma2/ipv6"
			if not isfile(enable_ipv6) and isfile(disable_ipv6):
				with open(disable_ipv6, "w") as ipv6:
					ipv6.write("1")
			if BoxInfo.getItem("WakeOnLAN"):
				eth = ""
				for ifacename in self.getInstalledAdapters():
					if ifacename.startswith("eth"):
						eth = ifacename
						break
				if config.network.wol.value:
					if not fileContains("/etc/crontab", f"ifup -v {eth}"):
						eConsoleAppContainer().execute(f"sed -i '$a@reboot root ifup -v {eth}' /etc/crontab ; /etc/init.d/crond restart")
				else:
					if fileContains("/etc/crontab", f"ifup -v {eth}"):
						eConsoleAppContainer().execute(f"sed -i '/@reboot root ifup -v {eth}/d' /etc/crontab")
		except OSError as err:
			print("[Network] Unable to apply IPv6 or Wake-on-LAN settings: %s" % err)
		self.ifaces[iface] = data
		self.loadNetworkConfig(iface, callback)

	def writeNetworkConfig(self):
		self.configuredInterfaces = []
		lines = ["# Automatically generated by Enigma2."]
		lines.append("# Do NOT change manually!")
		lines.append("")
		lines.append("auto lo")
		lines.append("iface lo inet loopback")
		lines.append("")
		for ifacename, iface in self.ifaces.items():
			if "dns-nameservers" in iface and iface['dns-nameservers']:
				dns = []
				for s in iface['dns-nameservers'].split()[1:]:
					dns.append((self.convertIP(s)))
				if dns:
					self.nameservers = dns
			if iface["up"]:
				if BoxInfo.getItem("WakeOnLAN"):
					if config.network.wol.value and "eth" in ifacename:
						lines.append(f"# auto {ifacename}")  # deactive auto ethx to activate WOL.
					else:
						lines.append(f"auto {ifacename}")
				else:
					lines.append(f"auto {ifacename}")
			if iface['dhcp']:
				if BoxInfo.getItem("WakeOnLAN"):
					lines.append(f"iface {ifacename} inet dhcp")
					lines.append("udhcpc_opts -S -T6 -t10")
				else:
					if iface["up"]:
						lines.append(f"iface {ifacename} inet dhcp")
						lines.append("udhcpc_opts -S -T6 -t10")
			if not iface['dhcp']:
				enabled = iface["up"] is True
				enabledComment = "" if enabled else "# "
				lines.append(f"{enabledComment}iface {ifacename} inet static")
				if "ip" in iface:
					dummy = ".".join([str(x) for x in iface["ip"]])
					lines.append(f"{enabledComment}	address {dummy}")
					dummy = ".".join([str(x) for x in iface["netmask"]])
					lines.append(f"{enabledComment}	netmask {dummy}")
					if "gateway" in iface:
						dummy = ".".join([str(x) for x in iface["gateway"]])
						lines.append(f"{enabledComment}	gateway {dummy}")
			if "configStrings" in iface:
				configStrings = iface["configStrings"]
				if not iface["up"]:
					configStrings = configStrings.split("\n")
					configStrings = [f"# {x}" for x in configStrings]
					configStrings = "\n".join(configStrings)
				lines.append(configStrings)
			if iface["up"]:
				if iface["preup"] and "configStrings" not in iface:
					lines.append(iface["preup"])
				if iface["predown"] and "configStrings" not in iface:
					lines.append(iface["predown"])
			if "dns-nameservers" in iface and iface["dns-nameservers"]:
				lines.append("dns-nameservers")
				for nameserver in iface["dns-nameservers"]:
					lines.append(f"{tuple(nameserver)}.{tuple(nameserver)}.{tuple(nameserver)}.{tuple(nameserver)}")
		lines.append("")
		if not fileWriteLines(self.networkConfigFile, lines, source=MODULE_NAME):
			return False
		self.configuredNetworkAdapters = self.configuredInterfaces
		self.writeNameserverConfig()
		return True

	def writeNameserverConfig(self):
		openresolv = fileContains("/etc/resolvconf.conf", "resolv_conf=/var/run/resolv.conf")
		var_run_resolvconf = exists(self.varResolvFile) or (
			islink(self.resolvFile) and realpath(self.resolvFile) == realpath(self.varResolvFile)) or openresolv
		use_dhcp_for_dns = False
		for iface in sorted(self.ifaces.keys()):
			if self.ifaces[iface]["up"] and self.ifaces[iface]["dhcp"]:
				use_dhcp_for_dns = True
				break
		if use_dhcp_for_dns and var_run_resolvconf and config.usage.dns.value == "dhcp-router":
			linked = islink(self.resolvFile)
			if not linked or (openresolv and realpath(self.resolvFile) != realpath(self.varResolvFile)):
				if linked:
					unlink(self.resolvFile)
				elif exists(self.resolvFile):
					remove(self.resolvFile)
				symlink(self.varResolvFile, self.resolvFile)
		else:
			if islink(self.resolvFile):
				unlink(self.resolvFile)
			with open(self.resolvFile, 'w') as fd:
				for nameserver in self.nameservers:
					fd.write("nameserver %d.%d.%d.%d\n" % tuple(nameserver))

	def loadNetworkConfig(self, iface, callback=None):
		interfaces = []
		# parse the interfaces-file
		try:
			fp = open(self.networkConfigFile, 'r')
			interfaces = fp.readlines()
			fp.close()
		except:
			print("[Network] interfaces - opening failed")

		ifaces = {}
		currif = ""
		for i in interfaces:
			split = i.strip().split(' ')
			if split[0] == "iface" and split[2] != "inet6":
				currif = split[1]
				ifaces[currif] = {}
				if len(split) == 4 and split[3] == "dhcp":
					ifaces[currif]["dhcp"] = True
				else:
					ifaces[currif]["dhcp"] = False
			if currif == iface:  # read information only for available interfaces
				if split[0] == "address":
					ifaces[currif]["address"] = list(map(int, split[1].split('.')))
					if "ip" in self.ifaces[currif]:
						if self.ifaces[currif]["ip"] != ifaces[currif]["address"] and not ifaces[currif]["dhcp"]:
							self.ifaces[currif]["ip"] = list(map(int, split[1].split('.')))
				if split[0] == "netmask":
					ifaces[currif]["netmask"] = list(map(int, split[1].split('.')))
					if "netmask" in self.ifaces[currif]:
						if self.ifaces[currif]["netmask"] != ifaces[currif]["netmask"] and not ifaces[currif]["dhcp"]:
							self.ifaces[currif]["netmask"] = list(map(int, split[1].split('.')))
				if split[0] == "gateway":
					ifaces[currif]["gateway"] = list(map(int, split[1].split('.')))
					if "gateway" in self.ifaces[currif]:
						if self.ifaces[currif]["gateway"] != ifaces[currif]["gateway"] and not ifaces[currif]["dhcp"]:
							self.ifaces[currif]["gateway"] = list(map(int, split[1].split('.')))
				if split[0] == "pre-up":
					if "preup" in self.ifaces[currif]:
						self.ifaces[currif]["preup"] = i
				if split[0] in ("pre-down", "post-down"):
					if "predown" in self.ifaces[currif]:
						self.ifaces[currif]["predown"] = i
		resolvconf = True
		for ifacename, iface in ifaces.items():
			if ifacename in self.ifaces:
				self.ifaces[ifacename]["dhcp"] = iface["dhcp"]
				if iface["dhcp"]:
					if islink(self.resolvFile) and not fileContains(self.varResolvFile, "nameserver"):
						resolvconf = False
						break
				elif exists(self.resolvFile):
					# dns_counter_number = 0
					with open(self.resolvFile, "r") as fr:
						# dns_counter_number = fr.read().split().count("nameserver")
						if not re.search(r'[1-9]', fr.read()):
							resolvconf = False
							break
		if not resolvconf:
			self.writeNameserverConfig()
		if not self.console.appContainers:
			# save configured interfacelist
			self.configuredNetworkAdapters = self.configuredInterfaces
			# load ns only once
			self.loadNameserverConfig()
			print("[Network] read configured interface:", ifaces)
			# remove any password before info is printed to the debug log
			safe_ifaces = self.ifaces.copy()
			for intf in safe_ifaces:
				if 'preup' in safe_ifaces[intf] and safe_ifaces[intf]['preup']:
					safe_ifaces[intf]['preup'] = re.sub(r' -k "\S*" ', ' -k ********* ', safe_ifaces[intf]['preup'])
			print("[Network] self.ifaces after loading:", safe_ifaces)
			self.config_ready = True
			self.msgPlugins()
			if callback is not None:
				callback(True)

	def loadNameserverConfig(self):
		ipRegexp = r"[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}"
		nameserverPattern = re.compile("nameserver +" + ipRegexp)
		ipPattern = re.compile(ipRegexp)

		resolv = []
		try:
			with open(self.resolvFile, 'r') as fd:
				resolv = fd.readlines()
			self.nameservers = []
		except Exception as err:
			print("[Network] DNS %s" % err)

		for line in resolv:
			if self.regExpMatch(nameserverPattern, line) is not None:
				ip = self.regExpMatch(ipPattern, line)
				if ip:
					self.nameservers.append(self.convertIP(ip))

		print("[Network] nameservers:", self.nameservers)

	def getInstalledAdapters(self):
		return [x for x in listdir('/sys/class/net') if not self.isBlacklisted(x)]

	def getConfiguredAdapters(self):
		return self.configuredNetworkAdapters

	def getNumberOfAdapters(self):
		return len(self.ifaces)

	def getFriendlyAdapterName(self, x):
		if x in self.friendlyNames.keys():
			return self.friendlyNames.get(x, x)
		self.friendlyNames[x] = self.getFriendlyAdapterNaming(x)
		return self.friendlyNames.get(x, x)  # when we have no friendly name, use adapter name

	def getFriendlyAdapterNaming(self, iface):
		name = None
		if self.isWirelessInterface(iface):
			if iface not in self.wlan_interfaces:
				name = _("WLAN connection")
				if len(self.wlan_interfaces):
					name += " " + str(len(self.wlan_interfaces) + 1)
				self.wlan_interfaces.append(iface)
		else:
			if iface not in self.lan_interfaces:
				if iface == "eth1":
					name = _("VLAN connection")
				else:
					ifacename = ""
					if iface.startswith("zt"):
						ifacename = _("VPN connection") + " " + "ZeroTier"
					elif iface.startswith("Wg"):
						ifacename = _("VPN connection") + " " + "WireGuard"
					name = iface.replace("eth0", _("LAN connection")).replace(iface, ifacename)
				if len(self.lan_interfaces) and not iface == "eth1":
					name += " "
				self.lan_interfaces.append(iface)
		return name

	def getFriendlyAdapterDescription(self, iface):
		if not self.isWirelessInterface(iface):
			return _('Ethernet network interface')  # noqa: F405

		moduledir = self.getWlanModuleDir(iface)
		if moduledir:
			name = basename(realpath(moduledir))
			if name.startswith('ath') or name.startswith('carl'):
				name = 'Atheros'
			elif name.startswith('rt2') or name.startswith('rt3') or name.startswith('rt5') or name.startswith('rt6') or name.startswith('rt7'):
				name = 'Ralink'
			elif name.startswith('zd'):
				name = 'Zydas'
			elif name.startswith('rtl') or name.startswith('r8'):
				name = 'Realtek'
			elif name.startswith('smsc'):
				name = 'SMSC'
			elif name.startswith('peg'):
				name = 'Pegasus'
			elif name.startswith('rn'):
				name = 'RNDIS'
			elif name.startswith('mw') or name.startswith('libertas'):
				name = 'Marvel'
			elif name.startswith('p5'):
				name = 'Prism'
			elif name.startswith('as') or name.startswith('ax'):
				name = 'ASIX'
			elif name.startswith('dm'):
				name = 'Davicom'
			elif name.startswith('mcs'):
				name = 'MosChip'
			elif name.startswith('at'):
				name = 'Atmel'
			elif name.startswith('iwm'):
				name = 'Intel'
			elif name.startswith('brcm') or name.startswith('bcm'):
				name = 'Broadcom'
			elif name == 'usb' and isdir('/sys/module/aic8800_fdrv'):
				name = 'AIC@8800'
			elif name == "wlan":
				name = name.upper()
		elif isdir('/tmp/bcm/' + iface):
			name = 'Broadcom'
		else:
			name = _('Unknown')  # noqa: F405

		return name + ' ' + _('wireless network interface')  # noqa: F405

	def getAdapterName(self, iface):
		return iface

	def getAdapterList(self):
		return list(self.ifaces.keys())

	def getAdapterAttribute(self, iface, attribute):
		return self.ifaces.get(iface, {}).get(attribute)

	def setAdapterAttribute(self, iface, attribute, value):
		print("[Network] setting for adapter", iface, "attribute", attribute, " to value", value)
		if iface in self.ifaces:
			self.ifaces[iface][attribute] = value

	def removeAdapterAttribute(self, iface, attribute):
		if iface in self.ifaces and attribute in self.ifaces[iface]:
			del self.ifaces[iface][attribute]

	def getNameserverList(self):
		if len(self.nameservers) == 0:
			return [[0, 0, 0, 0], [0, 0, 0, 0]]
		else:
			return self.nameservers

	def clearNameservers(self):
		self.nameservers = []

	def addNameserver(self, nameserver):
		if nameserver not in self.nameservers:
			self.nameservers.append(nameserver)

	def removeNameserver(self, nameserver):
		if nameserver in self.nameservers:
			self.nameservers.remove(nameserver)

	def changeNameserver(self, oldnameserver, newnameserver):
		if oldnameserver in self.nameservers:
			for i in range(len(self.nameservers)):
				if self.nameservers[i] == oldnameserver:
					self.nameservers[i] = newnameserver

	def resetNetworkConfig(self, mode='lan', callback=None):
		self.commands = []
		self.commands.append(self.avahi_daemon + " stop")
		for iface in self.ifaces.keys():
			if iface != 'eth0' or not self.onRemoteRootFS():
				self.commands.append(self.ip_bin + " addr flush dev " + iface + " scope global")
		self.commands.append(self.networking_initd + " stop")
		self.commands.append("killall -9 udhcpc")
		self.commands.append("rm -f /var/run/udhcpc*")
		self.resetNetworkConsole.eBatch(self.commands, self.resetNetworkFinishedCB, [mode, callback], debug=True)

	def resetNetworkFinishedCB(self, extra_args):
		(mode, callback) = extra_args
		if not self.resetNetworkConsole.appContainers:
			self.writeDefaultNetworkConfig(mode, callback)

	def writeDefaultNetworkConfig(self, mode='lan', callback=None):
		fp = open(self.networkConfigFile, 'w')
		fp.write("# automatically generated by enigma2\n# do NOT change manually!\n\n")
		fp.write("auto lo\n")
		fp.write("iface lo inet loopback\n\n")
		if mode == 'wlan':
			fp.write("auto wlan0\n")
			fp.write("iface wlan0 inet dhcp\n")
		if mode == 'wlan-mpci':
			fp.write("auto ath0\n")
			fp.write("iface ath0 inet dhcp\n")
		if mode == 'lan':
			fp.write("auto eth0\n")
			fp.write("iface eth0 inet dhcp\n")
		fp.write("\n")
		fp.close()

		self.commands = []
		if mode == 'wlan':
			self.commands.append(self.ifconfig_bin + " eth0 down")
			self.commands.append(self.ifconfig_bin + " ath0 down")
			self.commands.append(self.ifconfig_bin + " wlan0 up")
			self.commands.append(self.ifconfig_bin + " wlan3 up")
		if mode == 'wlan-mpci':
			self.commands.append(self.ifconfig_bin + " eth0 down")
			self.commands.append(self.ifconfig_bin + " wlan0 down")
			self.commands.append(self.ifconfig_bin + " ath0 up")
		if mode == 'lan':
			self.commands.append(self.ifconfig_bin + " eth0 up")
			self.commands.append(self.ifconfig_bin + " wlan0 down")
			self.commands.append(self.ifconfig_bin + " wlan3 down")
			self.commands.append(self.ifconfig_bin + " ath0 down")
		self.commands.append(self.avahi_daemon + " start")
		self.resetNetworkConsole.eBatch(self.commands, self.resetNetworkFinished, [mode, callback], debug=True)

	def resetNetworkFinished(self, extra_args):
		(mode, callback) = extra_args
		if not self.resetNetworkConsole.appContainers:
			if callback is not None:
				callback(True, mode)

	def checkNetworkState(self, statecallback):
		self.NetworkState = 0
		self.pingConsole = Console()
		for server in ("www.google.com", "www.bing.com", "www.microsoft.com"):
			self.pingConsole.ePopen((self.ping_bin, self.ping_bin, "-c", "1", server), self.checkNetworkStateFinished, statecallback)

	def checkNetworkStateFinished(self, result, retval, extra_args):
		(statecallback) = extra_args
		if self.pingConsole is not None:
			if retval == 0:
				self.pingConsole = None
				statecallback(self.NetworkState)
			else:
				self.NetworkState += 1
				if not self.pingConsole.appContainers:
					statecallback(self.NetworkState)

	def restartNetwork(self, callback=None):
		self.config_ready = False
		self.msgPlugins()
		self.commands = []
		self.commands.append(self.avahi_daemon + " stop")
		for iface in self.ifaces.keys():
			if iface != 'eth0' or not self.onRemoteRootFS():
				self.commands.append((self.ifdown_bin, self.ifdown_bin, iface))
				self.commands.append(self.ip_bin + " addr flush dev " + iface + " scope global")
		self.commands.append(self.networking_initd + " stop")
		self.commands.append("killall -9 udhcpc")
		self.commands.append("rm -f /var/run/udhcpc*")
		self.commands.append(self.networking_initd + " start")
		self.commands.append(self.avahi_daemon + " start")
		self.restartConsole.eBatch(self.commands, self.restartNetworkFinished, callback, debug=True, withResults=True)

	def restartNetworkFinished(self, extra_args, results):
		(callback) = extra_args
		if callback is not None:
			optional = (self.avahi_daemon + " stop", self.avahi_daemon + " start", "killall -9 udhcpc", "rm -f /var/run/udhcpc*")

			def required(command):
				if command in optional:
					return False
				if isinstance(command, tuple) and command[0] == self.ifdown_bin:
					return bool(self.getAdapterAttribute(command[-1], "up"))
				return True
			callback(all(retval == 0 for command, retval in results if required(command)))

	def getLinkState(self, iface, callback):
		self.linkConsole.ePopen((self.ethtool_bin, self.ethtool_bin, iface), self.getLinkStateFinished, callback)

	def getLinkStateFinished(self, result, retval, extra_args):
		(callback) = extra_args
		if not self.linkConsole.appContainers:
			callback(result)

	def stopPingConsole(self):
		if self.pingConsole is not None:
			self.pingConsole.killAll()

	def stopLinkStateConsole(self):
		self.linkConsole.killAll()

	def stopDNSConsole(self):
		if self.dnsConsole is not None:
			self.dnsConsole.killAll()

	def stopRestartConsole(self):
		self.restartConsole.killAll()

	def stopGetInterfacesConsole(self):
		self.console.killAll()

	def stopDeactivateInterfaceConsole(self):
		self.deactivateInterfaceConsole.killAll()

	def stopActivateInterfaceConsole(self):
		self.activateInterfaceConsole.killAll()

	def checkforInterface(self, iface):
		if self.getAdapterAttribute(iface, 'up') is True:
			return True
		try:
			up = call([self.ifconfig_bin, iface, "up"])
			down = call([self.ifconfig_bin, iface, "down"])
			if up or down:
				print("[Network] Interface check for %s failed: up=%s, down=%s" % (iface, up, down))
			return up == 0 and down == 0
		except OSError as err:
			print("[Network] Unable to check interface %s: %s" % (iface, err))
			return False

	def checkDNSLookup(self, statecallback):
		self.DnsState = 0
		self.dnsConsole = Console()
		for server in ("www.google.com", "www.bing.com", "www.microsoft.com"):
			self.dnsConsole.ePopen((self.nslookup_bin, self.nslookup_bin, server), self.checkDNSLookupFinished, statecallback)

	def checkDNSLookupFinished(self, result, retval, extra_args):
		(statecallback) = extra_args
		if self.dnsConsole is not None:
			if retval == 0:
				self.dnsConsole = None
				statecallback(self.DnsState)
			else:
				self.DnsState += 1
				if not self.dnsConsole.appContainers:
					statecallback(self.DnsState)

	def isPreparedWlanOnly(self, iface):
		marker = "/run/enigma2-wlan-prepared/" + iface
		if not isfile(marker) or not self.isWirelessInterface(iface):
			return False
		if any(exists(path) for path in (
			"/var/run/udhcpc.%s.pid" % iface,
			"/var/run/dhclient.%s.pid" % iface,
			"/var/run/dhcpcd-%s.pid" % iface,
			"/var/run/wpa_supplicant/" + iface,
		)):
			return False
		try:
			try:
				with open("/var/run/ifstate") as state:
					if any(line.split("=", 1)[0].strip() == iface for line in state):
						return False
			except FileNotFoundError:
				pass
			addresses = ni.ifaddresses(iface)
			if addresses.get(ni.AF_INET):
				return False
			if any(not IPv6Address(entry["addr"].split("%", 1)[0]).is_link_local for entry in addresses.get(ni.AF_INET6, [])):
				return False
		except (OSError, ValueError, KeyError) as err:
			print("[Network] Cannot verify prepared WLAN %s: %s" % (iface, err))
			return False
		return True

	def forgetPreparedWlan(self, iface):
		try:
			unlink("/run/enigma2-wlan-prepared/" + iface)
		except FileNotFoundError:
			pass
		except OSError as err:
			print("[Network] Cannot remove prepared WLAN state for %s: %s" % (iface, err))

	def deactivateInterface(self, ifaces, callback=None):
		self.config_ready = False
		self.msgPlugins()
		commands = []
		linkDownIfaces = []

		def buildCommands(iface):
			if self.isPreparedWlanOnly(iface):
				print("[Network] Deactivating scan-only WLAN %s without ifdown" % iface)
			else:
				commands.append((self.ifdown_bin, self.ifdown_bin, "-f", iface))
				pidfile = "/var/run/udhcpc.%s.pid" % iface
				if exists(pidfile):
					waitForDhcp = (
						'i=0; while [ -e "$1" ]; do '
						'if ! read -r pid < "$1"; then '
						'[ -e "$1" ] || exit 0; echo "Cannot read DHCP pidfile $1" >&2; exit 1; fi; '
						'case "$pid" in ""|*[!0-9]*) echo "Invalid DHCP pidfile $1" >&2; exit 1;; esac; '
						'[ -d "/proc/$pid" ] || exit 0; '
						'if [ "$i" -ge 50 ]; then echo "Timed out waiting for DHCP client $pid" >&2; exit 1; fi; '
						'sleep 0.1 || exit 1; i=$((i + 1)); done'
					)
					commands.append(("/bin/sh", "/bin/sh", "-c", waitForDhcp, "wait-udhcpc", pidfile))
			commands.append((self.ip_bin, self.ip_bin, "addr", "flush", "dev", iface, "scope", "global"))
			# wpa_supplicant sometimes doesn't quit properly on SIGTERM
			if exists('/var/run/wpa_supplicant/' + iface):
				commands.append("wpa_cli -i" + iface + " terminate")
			if iface.startswith("eth") or self.isWirelessInterface(iface):
				commands.append((self.ip_bin, self.ip_bin, "link", "set", "dev", iface, "down"))
				linkDownIfaces.append(iface)

		if isinstance(ifaces, (list, tuple)):
			for iface in ifaces:
				if iface != 'eth0' or not self.onRemoteRootFS():
					buildCommands(iface)
		else:
			if ifaces == 'eth0' and self.onRemoteRootFS():
				if callback is not None:
					callback(True)
				return
			buildCommands(ifaces)
		if not commands:
			if callback is not None:
				callback(True)
			return
		self.deactivateInterfaceConsole.eBatch(commands, self.deactivateInterfaceFinished, (ifaces, callback, linkDownIfaces), debug=True, withResults=True)

	def deactivateInterfaceFinished(self, extra_args, results):
		(ifaces, callback, linkDownIfaces) = extra_args
		if not self.deactivateInterfaceConsole.appContainers:
			success = all(retval == 0 for command, retval in results if not (isinstance(command, str) and command.startswith("wpa_cli ")))
			if success:
				for iface in linkDownIfaces:
					try:
						with open("/sys/class/net/%s/flags" % iface) as flags:
							if int(flags.read().strip(), 16) & 1:
								print("[Network] Interface %s is still up after deactivation" % iface)
								success = False
					except (OSError, ValueError) as err:
						print("[Network] Unable to verify deactivation of %s: %s" % (iface, err))
						success = False
			if success:
				for iface in ifaces if isinstance(ifaces, (list, tuple)) else (ifaces,):
					self.forgetPreparedWlan(iface)
			if not success or callback is None:
				self.getInterfaces()
			if callback is not None:
				callback(success)

	def activateInterface(self, iface, callback=None):
		if self.config_ready:
			self.config_ready = False
			self.msgPlugins()
		if iface == 'eth0' and self.onRemoteRootFS():
			if callback is not None:
				callback(True)
			return
		commands = []
		commands.append((self.ifup_bin, self.ifup_bin, iface))
		self.activateInterfaceConsole.eBatch(commands, self.activateInterfaceFinished, (iface, callback), debug=True, withResults=True)

	def activateInterfaceFinished(self, extra_args, results):
		iface, callback = extra_args
		if not self.activateInterfaceConsole.appContainers:
			success = all(retval == 0 for command, retval in results)
			if success:
				self.forgetPreparedWlan(iface)
			if not success or callback is None:
				self.getInterfaces()
			if callback is not None:
				callback(success)

	def sysfsPath(self, iface):
		try:
			return '/sys/class/net/' + iface
		except:
			pass

	def isWirelessInterface(self, iface):
		if iface in self.wlan_interfaces:
			return True
		if self.sysfsPath(iface):
			if isdir(self.sysfsPath(iface) + '/wireless'):
				return True

		# r871x_usb_drv on kernel 2.6.12 is not identifiable over /sys/class/net/'ifacename'/wireless so look also inside /proc/net/wireless
		device = re.compile('[a-z]{2,}[0-9]*:')
		ifnames = []
		print("[Network] Read /proc/net/wireless")
		fp = open('/proc/net/wireless', 'r')
		for line in fp:
			try:
				ifnames.append(device.search(line).group()[:-1])
			except AttributeError:
				pass
		if iface in ifnames:
			return True

		return False

	def canWakeOnWiFi(self, iface):
		if self.sysfsPath(iface) == "/sys/class/net/wlan3" and exists("/tmp/bcm/%s" % iface):
			return True

	def getWlanModuleDir(self, iface=None):
		if self.sysfsPath(iface) == "/sys/class/net/wlan3" and exists("/tmp/bcm/%s" % iface):
			devicedir = self.sysfsPath("sys0") + '/device'
		else:
			devicedir = self.sysfsPath(iface) + '/device'
		if not isdir(devicedir):
			return None
		moduledir = devicedir + '/driver/module'
		if isdir(moduledir):
			return moduledir

		# identification is not possible over default moduledir
		try:
			for x in listdir(devicedir):
				# rt3070 on kernel 2.6.18 registers wireless devices as usb_device (e.g. 1-1.3:1.0) and identification is only possible over /sys/class/net/'ifacename'/device/1-xxx
				if x.startswith("1-"):
					moduledir = devicedir + '/' + x + '/driver/module'
					if isdir(moduledir):
						return moduledir
			# rt73, zd1211b, r871x_usb_drv on kernel 2.6.12 can be identified over /sys/class/net/'ifacename'/device/driver, so look also here
			moduledir = devicedir + '/driver'
			if isdir(moduledir):
				return moduledir
		except:
			pass
		return None

	def detectWlanModule(self, iface=None):
		if not self.isWirelessInterface(iface):
			return None

		devicedir = self.sysfsPath(iface) + '/device'
		if isdir(devicedir + '/ieee80211'):
			return 'nl80211'

		moduledir = self.getWlanModuleDir(iface)
		if moduledir:
			module = basename(realpath(moduledir))
			if module in ('ath_pci', 'ath5k'):
				return 'madwifi'
			if module == 'rt73':
				return 'ralink'
			if module == 'zd1211b':
				return 'zydas'
			if module == 'brcm-systemport':
				return 'brcm-wl'
		return 'wext'

	def calc_netmask(self, nmask):
		from struct import pack
		from socket import inet_ntoa
		mask = 1 << 31
		cidr_range = range(0, 32)
		cidr = int(nmask)
		if cidr not in cidr_range:
			print('[Network] cidr invalid: %str' % cidr)
			return None
		else:
			nm = ((1 << cidr) - 1) << (32 - cidr)
			netmask = str(inet_ntoa(pack('>L', nm)))
			return netmask

	def msgPlugins(self):
		if self.config_ready is not None:
			for p in plugins.getPlugins(PluginDescriptor.WHERE_NETWORKCONFIG_READ):
				try:
					p.__call__(reason=self.config_ready)
				except:
					print("[Network] Plugin caused exception at WHERE_NETWORKCONFIG_READ")
					import traceback
					traceback.print_exc()

	def hotplug(self, event):
		interface = event['INTERFACE']
		if self.isBlacklisted(interface):
			return
		action = event['ACTION']
		if action == "add":
			print("[Network] Add new interface:", interface)
			self.getAddrInet(interface, None)
		elif action == "remove":
			print("[Network] Removed interface:", interface)
			try:
				del self.ifaces[interface]
			except KeyError:
				pass


iNetwork = Network()


def InitNetwork():
	pass
