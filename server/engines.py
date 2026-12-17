import subprocess
import time

from server.config import BB_TEST_TIMEOUT, DEFAULT_MOVETIME
from server.loaders import _extract_uci, _load_ext_module, _load_py_module


# ---------- UCI протокол ----------

def _uci_handshake(path, timeout=BB_TEST_TIMEOUT):
    """Пробуем поговорить по UCI. Возвращает (ok, name, level).

    level — необязательный `id level <...>` (нестандартный токен, чужие GUI
    его игнорируют): движок сам заявляет свой уровень при handshake."""
    try:
        proc = subprocess.Popen(
            [str(path)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1,
        )
    except Exception:
        return False, None, None

    ok, name, level = False, None, None
    try:
        if proc.poll() is None:
            try:
                proc.stdin.write("uci\n")
                proc.stdin.flush()
            except (BrokenPipeError, OSError):
                pass

        deadline = time.time() + timeout
        while time.time() < deadline:
            if proc.poll() is not None and proc.stdout.closed:
                break
            line = proc.stdout.readline()
            if not line:
                break
            s = line.strip()
            if s.startswith("id name"):
                name = s[len("id name"):].strip() or None
            if s.startswith("id level"):
                level = s[len("id level"):].strip() or None
            if s == "uciok":
                ok = True
                break
    except Exception:
        pass
    finally:
        try:
            proc.stdin.close()
        except Exception:
            pass
        try:
            proc.wait(timeout=2)
        except Exception:
            try: proc.kill()
            except Exception: pass
        try:
            proc.stdout.close()
        except Exception:
            pass
    return ok, name, level

def _make_uci_caller(path, movetime_ms=DEFAULT_MOVETIME):
    def call(fen, history=None):
        proc = subprocess.Popen(
            [str(path)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1,
        )
        try:
            proc.stdin.write("uci\n")
            proc.stdin.flush()
            while True:
                line = proc.stdout.readline()
                if not line:
                    raise RuntimeError("engine closed during uci")
                if line.strip() == "uciok":
                    break

            # Партии идут со стандартной позиции: историю отдаём как
            # `position startpos moves ...` — так движки видят партию,
            # а не только текущий FEN (нужно Psychopath'у See).
            if history:
                proc.stdin.write(f"position startpos moves {' '.join(history)}\n")
            else:
                proc.stdin.write(f"position fen {fen}\n")
            proc.stdin.write(f"go movetime {int(movetime_ms)}\n")
            proc.stdin.flush()

            while True:
                line = proc.stdout.readline()
                if not line:
                    raise RuntimeError("engine closed during go")
                s = line.strip()
                if s.startswith("bestmove"):
                    parts = s.split()
                    if len(parts) < 2:
                        raise RuntimeError(f"bad bestmove: {s}")
                    return parts[1]
        finally:
            try:
                proc.stdin.close()
            except Exception:
                pass
            try:
                proc.wait(timeout=2)
            except Exception:
                try: proc.kill()
                except Exception: pass
            try:
                proc.stdout.close()
            except Exception:
                pass
    return call


# ---------- обычные executable-боты (argv fen → stdout uci) ----------

def _make_argv_caller(path):
    def call(fen):
        res = subprocess.run(
            [str(path), fen],
            capture_output=True, text=True, timeout=BB_TEST_TIMEOUT,
        )
        if res.returncode != 0:
            raise RuntimeError(f"exit {res.returncode}: {res.stderr[:200]}")
        uci = _extract_uci(res.stdout)
        if not uci:
            raise RuntimeError(f"no uci in stdout: {res.stdout[:200]!r}")
        return uci
    return call


def _make_module_caller(path, kind):
    if kind == "extension":
        mod = _load_ext_module(path, f"bb_bots.{path.stem}")
    else:
        mod = _load_py_module(path, f"bb_bots.{path.stem}")
    if not callable(getattr(mod, "pick_move", None)):
        raise ValueError("pick_move(fen) not defined")
    return (lambda fen: mod.pick_move(fen)), mod


# ---------- детект типа ----------

def _detect_bb_kind(path):
    suffix = path.suffix.lower()
    if suffix in (".so", ".pyd", ".dylib"):
        return "extension"
    try:
        head = path.read_bytes()[:2]
    except Exception:
        head = b""
    if head == b"PK":
        return "zipapp"
    return "executable"
