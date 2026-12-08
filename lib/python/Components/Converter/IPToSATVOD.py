import NavigationInstance

from Components.Converter.Converter import Converter
from Tools.IPToSATVOD import isIPToSATVOD


class IPToSATVOD(Converter):
	def __init__(self, mode):
		Converter.__init__(self, mode)
		if mode not in ("Show", "Hide"):
			raise ValueError(f"Invalid IPToSATVOD mode: {mode}")
		self.mode = mode

	def __getattr__(self, name):
		return getattr(self.source, name)

	def getBoolean(self):
		nav = NavigationInstance.instance
		reference = nav and nav.getCurrentServiceReferenceOriginal()
		isVod = isIPToSATVOD(reference)
		if self.mode == "Hide":
			return not isVod
		if not isVod:
			return False
		service = nav.getCurrentService()
		seek = service and service.seek()
		length = seek and seek.getLength()
		return bool(length and length[0] == 0 and length[1] > 0)

	boolean = property(getBoolean)
