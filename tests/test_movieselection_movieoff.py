import ast
from pathlib import Path
from pickle import dump, load
import tempfile
from types import SimpleNamespace
import unittest


ROOT = Path(__file__).resolve().parents[1]


def load_classes():
	config_tree = ast.parse((ROOT / "lib" / "python" / "Components" / "config.py").read_text(encoding="utf-8"))
	names = {"ConfigElement", "choicesList", "descriptionsList", "ConfigSelection"}
	config_classes = [node for node in config_tree.body if isinstance(node, ast.ClassDef) and node.name in names]
	movie_tree = ast.parse((ROOT / "lib" / "python" / "Screens" / "MovieSelection.py").read_text(encoding="utf-8"))
	movie_class = next(node for node in movie_tree.body if isinstance(node, ast.ClassDef) and node.name == "MovieSelection")
	method_names = {"saveLocalSettings", "setNextMovieOffStatus", "setMovieOffStatus", "movieoffMenuCallback"}
	movie_methods = [node for node in movie_class.body if isinstance(node, ast.FunctionDef) and node.name in method_names]
	if len(movie_methods) != len(method_names):
		raise ValueError("Missing MovieSelection methods")
	movie = ast.ClassDef(name="MovieSelection", bases=[], keywords=[], body=movie_methods, decorator_list=[])
	list_tree = ast.parse((ROOT / "lib" / "python" / "Components" / "ConfigList.py").read_text(encoding="utf-8"))
	list_class = next(node for node in list_tree.body if isinstance(node, ast.ClassDef) and node.name == "ConfigList")
	is_changed = next(node for node in list_class.body if isinstance(node, ast.FunctionDef) and node.name == "isChanged")
	config_list = ast.ClassDef(name="ConfigList", bases=[], keywords=[], body=[is_changed], decorator_list=[])
	context = {"_": lambda text: text, "join": str, "dump": dump}
	module = ast.fix_missing_locations(ast.Module(body=config_classes + [movie, config_list], type_ignores=[]))
	exec(compile(module, "movieoff_test", "exec"), context)
	return context


class MovieOffTests(unittest.TestCase):
	def setUp(self):
		self.ctx = load_classes()
		selection = self.ctx["ConfigSelection"]([("quit", "Quit"), ("ask", "Ask"), ("pause", "Pause")], default="quit")
		selection.load()
		sort = self.ctx["ConfigSelection"]([("0", "Sort")], default="0")
		sort.load()
		self.movieoff = selection
		self.directory_mode = SimpleNamespace(value=False)
		self.ctx["config"] = SimpleNamespace(
			usage=SimpleNamespace(on_movie_eof=selection),
			movielist=SimpleNamespace(settings_per_directory=self.directory_mode, moviesort=sort,
				description=SimpleNamespace(value=0), last_videodir=SimpleNamespace(value="")),
		)
		self.saves = []
		self.ctx["configfile"] = SimpleNamespace(save=lambda: self.saves.append(selection.saved_value))
		self.screen = self.ctx["MovieSelection"]()
		self.screen.settings = {"movieoff": "quit", "moviesort": "0", "description": 0}
		self.screen.displayMovieOffStatus = lambda: None
		self.playback = self.ctx["ConfigList"]()
		self.playback.list = [("Behavior when a movie reaches the end", selection)]

	def test_cycle_saves_global_value_without_leaving_playback_dirty(self):
		self.screen.setNextMovieOffStatus()
		self.assertEqual(self.movieoff.value, "ask")
		self.assertEqual(self.movieoff.saved_value, "ask")
		self.assertEqual(self.saves, ["ask"])
		self.assertFalse(self.playback.isChanged())

	def test_menu_choice_applies_and_saves_global_value(self):
		self.screen.movieoffMenuCallback(("Pause", "pause"))
		self.assertEqual(self.movieoff.value, "pause")
		self.assertEqual(self.screen.settings["movieoff"], "pause")
		self.assertEqual(self.saves, ["pause"])
		self.assertFalse(self.playback.isChanged())
		self.screen.movieoffMenuCallback(None)
		self.assertEqual(self.saves, ["pause"])

	def test_directory_choice_keeps_per_directory_persistence(self):
		with tempfile.TemporaryDirectory() as directory:
			self.directory_mode.value = True
			self.ctx["config"].movielist.last_videodir.value = directory
			self.ctx["join"] = lambda folder, name: str(Path(folder) / name)
			self.screen.movieoffMenuCallback(("Ask", "ask"))
			with (Path(directory) / ".e2settings.pkl").open("rb") as file:
				self.assertEqual(load(file)["movieoff"], "ask")
			self.assertEqual(self.movieoff.value, "ask")
			self.assertFalse(self.playback.isChanged())
			self.assertEqual(self.saves, [])


if __name__ == "__main__":
	unittest.main()
