from os import waitpid
from enigma import eConsoleAppContainer


class ConsoleItem:
	def __init__(self, containers, cmd, callback, extraArgs, binary=False):
		self.containers = containers
		if isinstance(cmd, str):  # Until .execute supports a better API.
			cmd = [cmd]
		self.callback = callback
		self.extraArgs = extraArgs
		name = str(cmd)
		if name in self.containers:
			name = "%s@%s" % (name, hex(id(self)))  # Create a unique name.
		self.containers[name] = self
		self.name = name
		self.container = eConsoleAppContainer()
		self.binary = binary
		if callback:  # If the caller isn't interested in our results, we don't need to store the output either.
			self.appResults = []
			self.container.dataAvail.append(self.dataAvailCB)
		self.container.appClosed.append(self.appClosedCB)
		if len(cmd) > 1:
			print("[Console] Processing command '%s' with arguments '%s'." % (cmd[0], "', '".join(cmd[1:])))
		else:
			print("[Console] Processing command line '%s'." % cmd[0])
		retVal = self.container.execute(*cmd)
		if retVal:
			self.appClosedCB(retVal)
		if not callback:
			try:
				pid = self.container.getPID()
				print("[Console] Waiting for command (PID %d) to finish." % pid)
				pid, exitVal = waitpid(pid, 0)
			except OSError as err:
				print("[Console] Error %s: Wait for command to terminate failed!  (%s)" % (err.errno, err.strerror))

	def dataAvailCB(self, data):
		self.appResults.append(data)

	def appClosedCB(self, retVal):
		print("[Console] Command '%s' finished with exit status of %d." % (self.name, retVal))
		del self.containers[self.name]
		del self.container.dataAvail[:]
		del self.container.appClosed[:]
		del self.container
		callback = self.callback
		if callback:
			data = b"".join(self.appResults)
			data = data if self.binary else data.decode()
			callback(data, retVal, self.extraArgs)


class Console(object):
	"""
		Console by default will work with strings on callback.
		If binary data required class shoud be initialized with Console(binary=True)
	"""

	def __init__(self, binary=False):
		# Still called appContainers because Network.py, SoftwareTools.py
		# and WirelessLan/Wlan.py accesses it to know if there's still
		# stuff running.
		self.appContainers = {}
		self.binary = binary

	def ePopen(self, cmd, callback=None, extra_args=None):
		return ConsoleItem(self.appContainers, cmd, callback, extra_args, self.binary)

	def eBatch(self, cmds, callback, extra_args=None, debug=False, withResults=False):
		self.debug = debug
		cmd = cmds.pop(0)
		self.ePopen(cmd, self.eBatchCB, [cmds, callback, extra_args, cmd, [] if withResults else None])

	def eBatchCB(self, data, retVal, extraArg):
		(cmds, callback, extraArgs, completed, results) = extraArg
		if results is not None:
			results.append((completed, retVal))
		if self.debug:
			print("[Console] eBatch DEBUG: retVal=%s, cmds left=%d, data:\n%s" % (retVal, len(cmds), data))
		if cmds:
			cmd = cmds.pop(0)
			self.ePopen(cmd, self.eBatchCB, [cmds, callback, extraArgs, cmd, results])
		else:
			if results is None:
				callback(extraArgs)
			else:
				callback(extraArgs, results)

	def kill(self, name):
		if name in self.appContainers:
			print("[Console] Killing command '%s'." % name)
			self.appContainers[name].container.kill()

	def killAll(self):
		for name, item in self.appContainers.items():
			print("[Console] Killing all commands '%s'." % name)
			item.container.kill()
