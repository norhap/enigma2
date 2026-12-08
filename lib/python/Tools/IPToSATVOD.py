import hashlib
import json
import os


INDEX = "/etc/enigma2/iptosat_vod_posters.json"
_signature = None
_services = {}
_last_error = None


def isIPToSATVOD(reference):
	global _signature, _services, _last_error
	if reference is None:
		return False
	path = reference.getPath()
	if not path.lower().startswith(("http://", "https://")):
		return False
	signature = None
	try:
		stat = os.stat(INDEX)
		signature = (stat.st_ino, stat.st_size, stat.st_mtime_ns)
		if signature != _signature:
			with open(INDEX, encoding="utf-8") as file:
				services = json.load(file)
			if not isinstance(services, dict) or not all(isinstance(value, str) for value in services.values()):
				raise ValueError("Invalid VOD index")
			_services = services
			_signature = signature
			_last_error = None
	except FileNotFoundError:
		_signature = None
		_services = {}
		_last_error = None
		return False
	except (OSError, ValueError) as error:
		error_key = (signature, type(error), getattr(error, "errno", None))
		if error_key != _last_error:
			print(f"[IPToSATVOD] Cannot read VOD index: {type(error).__name__}")
		_last_error = error_key
		_signature = signature if isinstance(error, ValueError) else None
		_services = {}
		return False
	return hashlib.sha256(path.encode("utf-8")).hexdigest() in _services
