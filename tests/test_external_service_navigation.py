import ast
from functools import partial
from pathlib import Path
from types import SimpleNamespace
import unittest


class Reference:
	idDVB = 1
	isGroup = 128

	def __init__(self, service_type=1, path=""):
		self.type = service_type
		self.flags = 0
		self.path = path

	def getPath(self):
		return self.path

	def toString(self):
		return "1:0:1:7790:424:1:C00000:0:0:0:"


class Timer:
	def __init__(self):
		self.callback = []

	def start(self, delay, single_shot):
		self.delay = delay


def load_navigation():
	path = Path(__file__).resolve().parents[1] / "lib" / "python" / "Navigation.py"
	module = ast.parse(path.read_bytes(), filename=str(path))
	original = next(node for node in module.body if isinstance(node, ast.ClassDef) and node.name == "Navigation")
	method = next(node for node in original.body if isinstance(node, ast.FunctionDef) and node.name == "playService")
	isolated = ast.Module(body=[ast.ClassDef(name="Navigation", bases=[], keywords=[], body=[method], decorator_list=[])], type_ignores=[])
	value = lambda value: SimpleNamespace(value=value)
	namespace = {
		"exists": lambda path: False,
		"eServiceReference": Reference,
		"InfoBar": SimpleNamespace(instance=None),
		"SystemInfo": {
			"FCCactive": False,
			"DVB-T_priority_tuner_available": False,
			"DVB-C_priority_tuner_available": False,
			"DVB-S_priority_tuner_available": False,
			"ATSC_priority_tuner_available": False,
			"FBCTuner": False,
		},
		"config": SimpleNamespace(misc=SimpleNamespace(softcam_streamrelay_delay=value(0))),
		"getDVBIFallbackService": lambda ref, fallback: None,
		"eTimer": Timer,
		"boundFunction": partial,
		"streamrelay": SimpleNamespace(streamrelayChecker=lambda ref: (ref, False)),
		"ServiceReference": Reference,
	}
	exec(compile(ast.fix_missing_locations(isolated), str(path), "exec"), namespace)
	navigation = namespace["Navigation"]
	navigation.playServiceExtensions = []
	return navigation


class NavigationExternalServiceTest(unittest.TestCase):
	def setUp(self):
		self.calls = []
		self.native_result = 0
		self.navigation = load_navigation()()
		self.navigation.pnav = SimpleNamespace(
			stopService=lambda: self.calls.append("stop"),
			playService=lambda ref: self.native_play("normal"),
			playServiceWithoutDecoding=lambda ref: self.native_play("data"),
		)
		self.navigation.cancelStreamRetry = lambda: None
		self.navigation.cancelServiceRetry = lambda: None
		self.navigation.serviceHook = lambda ref: (ref, None)
		self.navigation.currentlyPlayingServiceOrGroup = None
		self.navigation.currentlyPlayingServiceReference = None
		self.navigation.isCurrentServiceStreamRelay = False
		self.navigation.firstStart = False
		self.navigation.dvbiFailureService = None

	def native_play(self, mode):
		self.calls.append(mode)
		return self.native_result

	def test_normal_playback_still_uses_normal_native_service(self):
		result = self.navigation.playService(Reference(), checkParentalControl=False)
		self.assertEqual(result, 0)
		self.assertEqual(self.calls, ["stop", "normal"])

	def test_data_mode_uses_native_service_without_decoding(self):
		result = self.navigation.playService(Reference(), checkParentalControl=False, onlyServiceData=True)
		self.assertEqual(result, 0)
		self.assertEqual(self.calls, ["stop", "data"])

	def test_failed_data_mode_reports_failure(self):
		self.native_result = -1
		result = self.navigation.playService(Reference(), checkParentalControl=False, onlyServiceData=True)
		self.assertEqual(result, 1)
		self.assertIsNone(self.navigation.currentlyPlayingServiceReference)

	def test_data_mode_rejects_non_dvb_without_stopping_service(self):
		result = self.navigation.playService(Reference(service_type=4097), onlyServiceData=True)
		self.assertEqual(result, 1)
		self.assertEqual(self.calls, [])

	def test_deferred_start_keeps_data_only_mode(self):
		self.navigation.isCurrentServiceStreamRelay = True
		self.navigation.playService.__globals__["config"].misc.softcam_streamrelay_delay.value = 100
		result = self.navigation.playService(Reference(), checkParentalControl=False, onlyServiceData=True)
		self.assertEqual(result, 0)
		self.assertEqual(self.calls, ["stop"])
		self.navigation.retryServicePlayTimer.callback[0]()
		self.assertEqual(self.calls, ["stop", "stop", "data"])

	def test_data_mode_rejects_async_extension(self):
		type(self.navigation).playServiceExtensions = [lambda navigation, ref, event, info: (ref, True)]
		result = self.navigation.playService(Reference(), checkParentalControl=False, onlyServiceData=True)
		self.assertEqual(result, 1)
		self.assertEqual(self.calls, ["stop"])


if __name__ == "__main__":
	unittest.main()
