from Components.GUIComponent import GUIComponent
from skin import getSkinFactor


class GUIAddon(GUIComponent):
	def __init__(self):
		GUIComponent.__init__(self)
		self.source = None
		self.sources = {}
		self.relatedScreen = None
		self._subscriptions = []

	def parseScale(self, value):
		# Replaces "f" with skin factor in non-coordinte fields and evaluates the formula
		try:
			val = int(value)
		except ValueError:
			f = getSkinFactor()  # noqa: F841
			try:
				val = int(eval(value))
			except Exception as err:
				print("[Skin] parseScale: %s '%s': formula '%s' cannot be evaluated!" % (type(err).__name__, err, value))
				val = 0
		return val

	def connectRelatedElement(self, relatedElementName, container):
		relatedElementNames = relatedElementName.split(",")
		if len(relatedElementNames) == 1:
			if relatedElementName == "session":
				self.source = container.session
			else:
				self.source = container[relatedElementName]
				self.sources[relatedElementName] = self.source
				if self.source and hasattr(self.source, "onVisibilityChange"):
					self.subscribe(self.source.onVisibilityChange, self.onSourceVisibleChanged)
		elif len(relatedElementNames) > 1:
			for x in relatedElementNames:
				if x in container:
					component = container[x]
					self.sources[x] = component
					if isinstance(component, GUIComponent) and x not in container.ignoreWidgets:
						container.ignoreWidgets.append(x)
		self.subscribe(container.onShow, self.onContainerShown)
		self.relatedScreen = container

	def subscribe(self, callbacks, callback):
		if callback not in callbacks:
			callbacks.append(callback)
			self._subscriptions.append((callbacks, callback))

	def GUIdelete(self):
		if hasattr(self, "textRenderer") and self.textRenderer.instance is not None:
			self.textRenderer.GUIdelete()
		GUIComponent.GUIdelete(self)

	def destroy(self):
		for callbacks, callback in self._subscriptions:
			if callback in callbacks:
				callbacks.remove(callback)
		self._subscriptions.clear()
		GUIComponent.destroy(self)

	def onContainerShown(self):  # This will be overwritten by subclass
		pass

	def onSourceVisibleChanged(self, visible):  # This will be overwritten by subclass
		pass
