import hashlib
import importlib.util
from importlib.machinery import ExtensionFileLoader, SourceFileLoader

from server.config import UCI_RE


# ---------- загрузка python-модулей ----------

def _load_py_module(path, mod_name):
    loader = SourceFileLoader(mod_name, str(path))
    spec = importlib.util.spec_from_file_location(mod_name, str(path), loader=loader)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _load_ext_module(path, mod_name):
    loader = ExtensionFileLoader(mod_name, str(path))
    spec = importlib.util.spec_from_file_location(mod_name, str(path), loader=loader)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _file_sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _extract_uci(text):
    for line in str(text).splitlines():
        m = UCI_RE.match(line)
        if m:
            return m.group(1).lower()
    return None
