import json
import re
import sys
import time

import chess

from server.config import (BB_DEFAULT_LEVELS, BB_DIR, BB_REGISTRY, BOTS_DIR,
                           BOT_MAX_ATTEMPTS, COMMENTATORS_DIR, DEFAULT_MOVETIME,
                           START_FEN)
from server.engines import (_detect_bb_kind, _make_argv_caller,
                            _make_module_caller, _make_uci_caller,
                            _uci_handshake)
from server.loaders import _extract_uci, _file_sha256, _load_py_module

_bots = {}
_commentators = {}


# ---------- реестр bb.json ----------

def _load_bb_registry():
    if not BB_REGISTRY.is_file():
        return {}
    try:
        return json.loads(BB_REGISTRY.read_text(encoding="utf-8"))
    except Exception:
        return {}


def _save_bb_registry(reg):
    BB_DIR.mkdir(parents=True, exist_ok=True)
    BB_REGISTRY.write_text(
        json.dumps(reg, ensure_ascii=False, indent=2, sort_keys=True),
        encoding="utf-8",
    )


# ---------- загрузка всех .bb ----------

def load_binary_bots():
    if not BB_DIR.is_dir():
        return

    registry = _load_bb_registry()
    present = set()

    for p in sorted(BB_DIR.glob("*.bb")):
        present.add(p.name)
        existing = dict(registry.get(p.name) or {})

        try:
            sha = _file_sha256(p)
            kind = _detect_bb_kind(p)
            name = existing.get("name")
            level = existing.get("level")
            movetime = int(existing.get("movetime_ms", DEFAULT_MOVETIME))

            # Кеш пробы: бинарник не менялся (sha256 совпал) с прошлого
            # успешного старта — handshake и тестовый запуск пропускаем,
            # caller строим сразу. Иначе (новый/заменённый/битый) — полная
            # проба, как раньше.
            cached_ok = (existing.get("status") == "ok"
                         and existing.get("sha256") == sha
                         and existing.get("kind") in ("uci", "executable"))
            if cached_ok:
                kind = existing["kind"]
                if kind == "uci":
                    caller = _make_uci_caller(p, movetime_ms=movetime)
                    level = level or BB_DEFAULT_LEVELS.get(p.name, "hard")
                else:
                    caller = _make_argv_caller(p)
                    level = level or "medium"
                name = name or p.stem

            elif kind in ("extension", "zipapp"):
                caller, mod = _make_module_caller(p, kind)
                name = name or getattr(mod, "NAME", p.stem)
                level = level or getattr(mod, "LEVEL", "medium")

            elif kind == "executable":
                ok, uci_name, uci_level = _uci_handshake(p)
                if ok:
                    kind = "uci"
                    caller = _make_uci_caller(p, movetime_ms=movetime)
                    name = name or uci_name or p.stem
                    # движок сам заявляет уровень (id level), реестр — второй источник,
                    # BB_DEFAULT_LEVELS — последнийfallback для молчащих движков
                    level = level or uci_level or BB_DEFAULT_LEVELS.get(p.name, "hard")
                else:
                    caller = _make_argv_caller(p)
                    name = name or p.stem
                    level = level or "medium"

            else:
                raise ValueError(f"unsupported kind: {kind}")

            # тест на стартовой позиции (свежепробованные бинарники)
            if not cached_ok:
                raw = caller(START_FEN)
                test_uci = _extract_uci(str(raw)) or str(raw).strip()
                if not test_uci:
                    raise ValueError(f"test returned no uci: {raw!r}")
                move = chess.Move.from_uci(test_uci)
                if move not in chess.Board(START_FEN).legal_moves:
                    raise ValueError(f"test move not legal: {test_uci}")

            _bots[p.stem] = {
                "key": p.stem,
                "name": name,
                "level": level,
                "type": "bin",
                "kind": kind,
                "call": caller,
            }

            registry[p.name] = {
                "name": name,
                "level": level,
                "kind": kind,
                "movetime_ms": movetime,
                "sha256": sha,
                "status": "ok",
                "error": None,
                "loaded_at": time.strftime("%Y-%m-%dT%H:%M:%S"),
            }

        except Exception as e:
            existing.update({
                "status": "failed",
                "error": str(e),
                "loaded_at": time.strftime("%Y-%m-%dT%H:%M:%S"),
            })
            registry[p.name] = existing
            print(f"[bb] failed {p.name}: {e}", file=sys.stderr)

    for name in list(registry.keys()):
        if name not in present:
            del registry[name]

    _save_bb_registry(registry)


# ---------- обычные .bpy ----------

def load_bots():
    _bots.clear()
    if BOTS_DIR.is_dir():
        for p in sorted(BOTS_DIR.glob("*.bpy")):
            try:
                mod = _load_py_module(p, f"bots.{p.stem}")
                if not callable(getattr(mod, "pick_move", None)):
                    raise ValueError("pick_move(fen) not defined")
                _bots[p.stem] = {
                    "key": p.stem,
                    "name": getattr(mod, "NAME", p.stem),
                    "level": getattr(mod, "LEVEL", "medium"),
                    "type": "py",
                    "module": mod,
                }
            except Exception as e:
                print(f"[bots] failed to load {p.name}: {e}", file=sys.stderr)
    load_binary_bots()


def load_commentators():
    _commentators.clear()
    if not COMMENTATORS_DIR.is_dir():
        return
    for p in sorted(COMMENTATORS_DIR.glob("*.bpy")):
        try:
            mod = _load_py_module(p, f"commentators.{p.stem}")
            if not callable(getattr(mod, "comment", None)):
                raise ValueError("comment(...) not defined")
            _commentators[p.stem] = {
                "key": p.stem,
                "name": getattr(mod, "NAME", p.stem),
                "title": getattr(mod, "TITLE", getattr(mod, "NAME", p.stem)),
                "icon": getattr(mod, "ICON", "pawn"),
                "samples": list(getattr(mod, "SAMPLES", []) or []),
                "rating": getattr(mod, "RATING", 0),
                "module": mod,
            }
        except Exception as e:
            print(f"[commentators] failed to load {p.name}: {e}", file=sys.stderr)


def bot_list():
    return [{"key": b["key"], "name": b["name"], "level": b["level"],
             "type": b.get("type", "py")}
            for b in _bots.values()]


def _commentator_rank(key):
    m = re.match(r'^(?P<base>.+?)-v(?P<ver>\d+)$', key)
    if m:
        base = m.group('base')
        ver = int(m.group('ver'))
    else:
        base = key
        ver = 0
    bm = re.search(r'(\d+)$', base)
    base_rank = int(bm.group(1)) if bm else 1
    return (base_rank, ver)


def latest_commentator_key():
    if not _commentators:
        return None
    return max(_commentators.keys(), key=_commentator_rank)


def commentator_list():
    items = [{"key": c["key"], "name": c["name"], "title": c["title"],
              "icon": c["icon"], "samples": c["samples"], "rating": c["rating"]}
             for c in _commentators.values()]
    items.sort(key=lambda x: _commentator_rank(x["key"]), reverse=True)
    return items


# ---------- ход бота ----------

def _call_bot(entry, fen, history=None):
    if entry.get("type") == "bin":
        return entry["call"](fen, history)
    return entry["module"].pick_move(fen)


def try_bot_move(bot_key, board):
    entry = _bots.get(bot_key)
    if not entry:
        return None
    history = [m.uci() for m in board.move_stack]
    for _ in range(BOT_MAX_ATTEMPTS):
        try:
            uci = _call_bot(entry, board.fen(), history)
            move = chess.Move.from_uci(str(uci))
            if move in board.legal_moves:
                return move
            print(f"[bot] {bot_key} illegal move: {uci}", file=sys.stderr)
        except Exception as e:
            print(f"[bot] {bot_key} attempt failed: {e}", file=sys.stderr)
    return None
