from Components.GUIComponent import GUIComponent
from Components.VariableValue import VariableValue

from enigma import eSlider


class VolumeBar(VariableValue, GUIComponent):
	def __init__(self):
		VariableValue.__init__(self)
		GUIComponent.__init__(self)

	GUI_WIDGET = eSlider

	def postWidgetCreate(self, instance):
		instance.setRange(0, 100)
		instance.setValue(self.getValue())  # Keep the value when a skin change replaces the widget.
