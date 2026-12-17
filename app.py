import hashlib
import importlib.util
import json
import os
import random
import re
import subprocess
import sys
import threading
import time
import uuid
from importlib.machinery import ExtensionFileLoader, SourceFileLoader
from pathlib import Path

import chess
from flask import Flask, Response, jsonify, request, send_from_directory, stream_with_context

BASE = Path(__file__).resolve().parent
HTML_DIR = BASE / "html"
BOTS_DIR = BASE / "bpy"
BB_DIR = BOTS_DIR / "bb"
BB_REGISTRY = BB_DIR / "bb.json"
COMMENTATORS_DIR = BOTS_DIR / "bcpy"
GAMES_DIR = BASE / "games"
GAMES_DIR.mkdir(exist_ok=True)

BOT_MAX_ATTEMPTS = 3
BB_TEST_TIMEOUT = 150
DEFAULT_MOVETIME = 5000

# Уровни для UCI-движков, у которых нет записи в bb.json (реестр не в git:
# на свежем клоне файл создаётся с нуля, и уровень надо брать отсюда).
BB_DEFAULT_LEVELS = {
    "extra-hard.bb": "hard",
    "not-impossible.bb": "Impossible",
    "impossible.bb": "Impossible",
    "extra-impossible.bb": "Extra Impossible",
    "bitch-slay.bb": "Bitch Slay",
    "slay.bb": "Slay",
    "see.bb": "¿¿¿",
}
START_FEN = chess.STARTING_FEN
UCI_RE = re.compile(r'^\s*([a-h][1-8][a-h][1-8][qrbnQRBN]?)\s*$')

app = Flask(__name__, static_folder=None)

_bots = {}
_commentators = {}
_games = {}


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
            kind = _detect_bb_kind(p)
            name = existing.get("name")
            level = existing.get("level")
            movetime = int(existing.get("movetime_ms", DEFAULT_MOVETIME))

            if kind in ("extension", "zipapp"):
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

            # тест на стартовой позиции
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
                "sha256": _file_sha256(p),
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


# ---------- комментаторы ----------

def _build_context(g, mover_side, mover_spec):
    white, black = g["white"], g["black"]
    human_sides = []
    if white.get("type") == "human":
        human_sides.append("w")
    if black.get("type") == "human":
        human_sides.append("b")
    return {
        "mover": mover_spec.get("type", "bot"),
        "mover_name": mover_spec.get("bot") or "human",
        "mover_side": "w" if mover_side == chess.WHITE else "b",
        "white_type": white.get("type"),
        "white_name": white.get("bot") or "human",
        "black_type": black.get("type"),
        "black_name": black.get("bot") or "human",
        "human_sides": human_sides,
        "move_number": len(g["history_san"]) + 1,
    }


def _is_see_game(g):
    """Партия против See: комментатор молчит, счета королевы заблокированы."""
    return (g["white"].get("bot") == "see" or g["black"].get("bot") == "see")


def _run_commentator(g, fen_before, uci, history_before, mover_side, mover_spec, ctx):
    if _is_see_game(g):
        return None
    key = g.get("commentator_key")
    if not key or key not in _commentators:
        return None
    entry = _commentators[key]
    try:
        return entry["module"].comment(fen_before, uci, history_before, ctx)
    except Exception as e:
        print(f"[commentator] {key} failed: {e}", file=sys.stderr)
        return None


def _commentator_worker(g, seq, fen_before, uci, history_before, mover_side, mover_spec, ctx):
    result = _run_commentator(g, fen_before, uci, history_before, mover_side, mover_spec, ctx)
    if result and seq > g.get("last_comment_seq", 0):
        if isinstance(result, dict):
            entry = {"ply": seq, "text": result.get("text")}
            if result.get("sticker"):
                entry["sticker"] = result["sticker"]
        else:
            entry = {"ply": seq, "text": result}
        if not entry["text"]:
            return
        g["last_comment"] = entry["text"]
        g["last_comment_seq"] = seq
        g["comments"] = (g.get("comments") or [])[-199:] + [entry]


def spawn_commentator(g, seq, fen_before, uci, history_before, mover_side, mover_spec, ctx):
    threading.Thread(
        target=_commentator_worker,
        args=(g, seq, fen_before, uci, history_before, mover_side, mover_spec, ctx),
        daemon=True,
    ).start()


# ---------- партии ----------

def parse_side(spec):
    t = (spec or {}).get("type")
    if t == "human":
        return {"type": "human"}
    if t == "bot":
        key = spec.get("bot")
        if key not in _bots:
            raise ValueError(f"unknown bot: {key}")
        return {"type": "bot", "bot": key, "level": _bots[key]["level"]}
    raise ValueError("bad side spec")


def add_notice(g, text):
    g["notices"].append(text)
    g["notices"] = g["notices"][-20:]


_GIFT_PIECE_VALUES = {chess.PAWN: 1, chess.KNIGHT: 3, chess.BISHOP: 3,
                      chess.ROOK: 5, chess.QUEEN: 9}


def _gift_material_diff(board, color):
    diff = 0
    for _, p in board.piece_map().items():
        if p.piece_type == chess.KING:
            continue
        v = _GIFT_PIECE_VALUES[p.piece_type]
        diff += v if p.color == color else -v
    return diff


def _plural(n, one, few, many):
    if n % 10 == 1 and n % 100 != 11:
        return one
    if n % 10 in (2, 3, 4) and not 12 <= n % 100 <= 14:
        return few
    return many


def _sticker(centry, key):
    mapping = getattr(centry["module"], "STICKERS", None) or {}
    if not isinstance(mapping, dict):
        return None
    p = mapping.get(key)
    if p and (HTML_DIR / p.lstrip("/")).is_file():
        return p
    return None


def _queen_comment(g, seq, centry, pool, sticker_key, **subs):
    text = random.choice(pool)
    for _ in range(5):
        if len(pool) < 2 or text != g.get("last_comment"):
            break
        text = random.choice(pool)
    for k, v in subs.items():
        text = text.replace("{" + k + "}", str(v))
    entry = {"ply": seq, "text": text}
    st = _sticker(centry, sticker_key)
    if st:
        entry["sticker"] = st
    g["last_comment"] = text
    g["last_comment_seq"] = seq
    g["comments"] = (g.get("comments") or [])[-199:] + [entry]


def _buy_victory(g, seq, centry, color):
    result = "1-0" if color == chess.WHITE else "0-1"
    finish(g, result)
    add_notice(g, f"💅 {centry['title']} просто купила тебе победу. Чек оплатой с бриллиантов.")
    _queen_comment(g, seq, centry,
                   getattr(centry["module"], "VICTORY_POOL", None) or ["Я купила победу 💅"],
                   "victory", title=centry["title"])


def _buy_everything(board, color):
    """Восстанавливает все потерянные фигуры цвета за счёт спонсора."""
    counts = {}
    for _, p in board.piece_map().items():
        if p.color == color and p.piece_type != chess.KING:
            counts[p.piece_type] = counts.get(p.piece_type, 0) + 1
    full = {chess.PAWN: 8, chess.KNIGHT: 2, chess.BISHOP: 2, chess.ROOK: 2, chess.QUEEN: 1}
    missing = []
    for t, n in full.items():
        missing += [t] * max(0, n - counts.get(t, 0))
    if not missing:
        return 0
    missing.sort(key=lambda t: 0 if t == chess.PAWN else 1)
    home1 = chess.BB_RANK_1 if color == chess.WHITE else chess.BB_RANK_8
    home2 = chess.BB_RANK_2 if color == chess.WHITE else chess.BB_RANK_7
    slots = ([sq for sq in chess.SquareSet(home2) if board.piece_at(sq) is None]
             + [sq for sq in chess.SquareSet(home1) if board.piece_at(sq) is None])
    restored = 0
    for sq in slots:
        if not missing:
            break
        t = missing[0]
        if t == chess.PAWN and sq not in chess.SquareSet(home2):
            continue
        board.set_piece_at(sq, chess.Piece(t, color))
        missing.pop(0)
        restored += 1
    return restored


def sugar_mommy(g, seq):
    """Капризы Истинной королевы после хода бота:
    1. Человек в минусе 25+ — она покупает победу.
    2. Минус 9+ — покупает ферзя. Минус 20+ — скупает всё потерянное.
    3. Редкий каприз: платит врагу за смену позиции (меняет местами
       две фигуры врага)."""
    centry = _commentators.get(g.get("commentator_key"))
    if not centry or not getattr(centry["module"], "SUGAR_MOMMY", False):
        return
    if _is_see_game(g):
        return  # Истинная королева бессильна: её счета заблокировали
    if g["status"] != "playing":
        return
    b = g["board"]

    for color, side in ((chess.WHITE, g["white"]), (chess.BLACK, g["black"])):
        if side.get("type") != "human" or b.turn != color:
            continue
        if _gift_material_diff(b, color) <= -25:
            _buy_victory(g, seq, centry, color)
            return

    for color, side in ((chess.WHITE, g["white"]), (chess.BLACK, g["black"])):
        if side.get("type") != "human":
            continue
        if b.turn != color:
            continue
        diff = _gift_material_diff(b, color)
        if diff > -9:
            continue
        if seq - g.get("last_gift_seq", -100) < 10:
            continue
        if diff <= -20:
            restored = _buy_everything(b, color)
            if not restored:
                return
            g["last_gift_seq"] = seq
            add_notice(g, f"💅 {centry['title']} купила тебе всё заново "
                          f"({restored} {_plural(restored, 'фигуру', 'фигуры', 'фигур')})")
            _queen_comment(g, seq, centry,
                           getattr(centry["module"], "GIFT_ALL_POOL", None) or ["Я купила всё 💅"],
                           "gift", n=restored, title=centry["title"])
            return
        home_rank = chess.BB_RANK_1 if color == chess.WHITE else chess.BB_RANK_8
        empties = [sq for sq in chess.SquareSet(home_rank) if b.piece_at(sq) is None]
        if not empties:
            empties = [sq for sq in range(64) if b.piece_at(sq) is None]
        if not empties:
            return
        sq = random.choice(empties)
        b.set_piece_at(sq, chess.Piece(chess.QUEEN, color))
        g["last_gift_seq"] = seq
        add_notice(g, f"💅 {centry['title']} купила тебе ферзя ({chess.square_name(sq)})")
        _queen_comment(g, seq, centry,
                       getattr(centry["module"], "GIFT_POOL", None) or ["Купила тебе ферзя 💅"],
                       "gift")
        return

    if g["status"] != "playing":
        return
    enemy_color = None
    if g["black"].get("type") == "bot":
        enemy_color = chess.BLACK
    elif g["white"].get("type") == "bot":
        enemy_color = chess.WHITE
    if enemy_color is None or b.turn == enemy_color:
        return
    if seq - g.get("last_swap_seq", -100) < 30:
        return
    if random.random() > 0.15:
        return
    pieces = [sq for sq in range(64)
              if (p := b.piece_at(sq)) and p.color == enemy_color
              and p.piece_type != chess.KING]
    if len(pieces) < 2:
        return
    for _ in range(20):
        a, c = random.sample(pieces, 2)
        pa, pc = b.piece_at(a), b.piece_at(c)
        b.set_piece_at(a, pc)
        b.set_piece_at(c, pa)
        if b.status() == chess.STATUS_VALID:
            g["last_swap_seq"] = seq
            add_notice(g, f"💅 {centry['title']} оплатила врагу смену позиции "
                          f"({chess.square_name(a)} ↔ {chess.square_name(c)})")
            _queen_comment(g, seq, centry,
                           getattr(centry["module"], "SWAP_POOL", None) or ["Я поменяла врагу позицию 💅"],
                           "swap", title=centry["title"])
            return
        b.set_piece_at(a, pa)
        b.set_piece_at(c, pc)


def state(g):
    b = g["board"]
    ckey = g.get("commentator_key")
    centry = _commentators.get(ckey)
    cname = centry["name"] if centry else None
    ctitle = centry["title"] if centry else None
    cicon = centry["icon"] if centry else None
    return {
        "id": g["id"],
        "fen": b.fen(),
        "turn": "white" if b.turn else "black",
        "history": g["history_san"],
        "white": g["white"],
        "black": g["black"],
        "status": g["status"],
        "result": g["result"],
        "notices": g["notices"],
        "bot_delay": g["bot_delay"],
        "comment": g.get("last_comment"),
        "comments": list(g.get("comments") or []),
        "commentator": ckey,
        "commentator_name": cname,
        "commentator_title": ctitle,
        "commentator_icon": cicon,
        "legal_moves": [m.uci() for m in b.legal_moves] if g["status"] == "playing" else [],
        "last_move": b.peek().uci() if b.move_stack else None,
    }


def current_side(g):
    return g["white"] if g["board"].turn else g["black"]


def set_side(g, side):
    if g["board"].turn == chess.WHITE:
        g["white"] = side
    else:
        g["black"] = side


def finish(g, result):
    g["status"] = "finished"
    g["result"] = result
    save_game(g)


# ---------- сохранение партий ----------

def _game_winner(result):
    if result == "1-0":
        return "white"
    if result == "0-1":
        return "black"
    if result == "1/2-1/2":
        return "draw"
    return None


def _new_game_id():
    while True:
        gid = uuid.uuid4().hex[:8]
        if gid not in _games and not (GAMES_DIR / f"{gid}.json").exists():
            return gid


def _side_spec(spec):
    if not isinstance(spec, dict):
        return {"type": "human"}
    out = {"type": spec.get("type", "human")}
    if out["type"] == "bot":
        out["bot"] = spec.get("bot")
        out["level"] = spec.get("level", "medium")
    return out


def save_game(g):
    record = {
        "id": g["id"],
        "status": g["status"],
        "result": g["result"],
        "fen": g["board"].fen(),
        "white": g["white"],
        "black": g["black"],
        "bot_delay": g.get("bot_delay", 1.0),
        "commentator_key": g.get("commentator_key"),
        "ply": len(g["history_san"]),
        "history_san": list(g["history_san"]),
        "updated_at": time.time(),
    }
    path = GAMES_DIR / f"{g['id']}.json"
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(record, ensure_ascii=False, indent=2), encoding="utf-8")
    tmp.replace(path)


def _load_game_record(gid):
    if not re.fullmatch(r"[0-9a-f]{8}", str(gid)):
        return None
    path = GAMES_DIR / f"{gid}.json"
    if not path.is_file():
        return None
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def _game_from_record(record):
    fen = record.get("fen")
    if fen:
        try:
            board = chess.Board(fen)
        except ValueError:
            return None
    else:
        board = chess.Board()
        try:
            for san in record.get("history_san", []):
                board.push_san(san)
        except ValueError:
            return None

    g = {
        "id": record["id"],
        "board": board,
        "white": _side_spec(record.get("white")),
        "black": _side_spec(record.get("black")),
        "history_san": list(record.get("history_san", [])),
        "status": record.get("status", "finished"),
        "result": record.get("result"),
        "notices": [],
        "bot_delay": float(record.get("bot_delay", 1.0)),
        "last_move_at": time.time(),
        "commentator_key": record.get("commentator_key"),
        "last_comment": None,
        "last_comment_seq": 0,
        "move_seq": 0,
        "comments": [],
        "_restored": True,
    }
    return g


def _side_summary(spec):
    if not isinstance(spec, dict):
        return {"type": "human"}
    if spec.get("type") == "bot":
        bot = _bots.get(spec.get("bot"))
        name = bot["name"] if bot else spec.get("bot")
        return {"type": "bot", "bot": name}
    return {"type": "human"}


def game_summary(record):
    return {
        "winner": _game_winner(record.get("result")),
        "white": _side_summary(record.get("white")),
        "black": _side_summary(record.get("black")),
        "ply": record.get("ply", 0),
        "status": record.get("status"),
        "updated_at": record.get("updated_at", 0),
    }


def apply_move(g, move):
    b = g["board"]
    fen_before = b.fen()
    uci = move.uci()
    history_before = list(g["history_san"])
    mover_side = b.turn
    mover_spec = g["white"] if mover_side == chess.WHITE else g["black"]

    san = b.san(move)
    g["history_san"].append(san)
    captured = b.piece_at(move.to_square)
    prev_capture_val = g.get("cur_capture_val", 0)
    b.push(move)
    g["last_move_at"] = time.time()

    if g.get("commentator_key"):
        g["move_seq"] = g.get("move_seq", 0) + 1
        ctx = _build_context(g, mover_side, mover_spec)
        ctx["prev_capture_val"] = prev_capture_val
        g["cur_capture_val"] = (_GIFT_PIECE_VALUES.get(captured.piece_type, 0)
                                if captured else 0)
        sugar_mommy(g, g["move_seq"])
        spawn_commentator(g, g["move_seq"], fen_before, uci, history_before,
                          mover_side, mover_spec, ctx)

    if b.is_game_over():
        if b.is_checkmate():
            finish(g, "0-1" if b.turn else "1-0")
        else:
            finish(g, "1/2-1/2")


def bot_move(g):
    side = current_side(g)
    if side["type"] != "bot":
        return

    move = try_bot_move(side["bot"], g["board"])

    if move is None:
        level = side["level"]
        reserve_key = f"reserve_{level}"
        if reserve_key in _bots and reserve_key != side["bot"]:
            add_notice(g, f"Упс, с ботом «{side['bot']}» неполадка — переключаю на резерв «{reserve_key}»")
            side = {"type": "bot", "bot": reserve_key, "level": _bots[reserve_key]["level"]}
            set_side(g, side)
            move = try_bot_move(side["bot"], g["board"])

    if move is None:
        add_notice(g, "Резервный бот тоже не смог — играю случайный легальный ход")
        move = random.choice(list(g["board"].legal_moves))

    apply_move(g, move)


def advance(g):
    if g["status"] != "playing":
        return
    if current_side(g)["type"] != "bot":
        return
    if g.get("_advancing"):
        return
    if time.time() - g["last_move_at"] < g["bot_delay"]:
        return
    g["_advancing"] = True
    try:
        bot_move(g)
    finally:
        g["_advancing"] = False


# ---------- статика ----------

@app.route("/")
def index():
    return send_from_directory(HTML_DIR, "index.html")


@app.route("/<path:name>")
def static_files(name):
    return send_from_directory(HTML_DIR, name)


# ---------- API ----------

@app.get("/api/bots")
def api_bots():
    load_bots()
    return jsonify(bot_list())


@app.get("/api/bots/commentators/")
def api_commentators():
    load_commentators()
    return jsonify(commentator_list())


@app.post("/api/game")
def api_new_game():
    data = request.get_json(force=True, silent=True) or {}
    try:
        white = parse_side(data.get("white", {"type": "human"}))
        black = parse_side(data.get("black", {"type": "human"}))
    except ValueError as e:
        return jsonify({"error": str(e)}), 400

    try:
        delay = float(data.get("bot_delay", 1.0))
    except (TypeError, ValueError):
        delay = 1.0
    delay = max(0.0, min(10.0, delay))

    csel = data.get("commentator", "latest")
    if csel == "none":
        commentator_key = None
    elif not csel or csel == "latest":
        commentator_key = latest_commentator_key()
    elif csel in _commentators:
        commentator_key = csel
    else:
        commentator_key = latest_commentator_key()

    g = {
        "id": _new_game_id(),
        "board": chess.Board(),
        "white": white,
        "black": black,
        "history_san": [],
        "status": "playing",
        "result": None,
        "notices": [],
        "bot_delay": delay,
        "last_move_at": time.time(),
        "commentator_key": commentator_key,
        "last_comment": None,
        "last_comment_seq": 0,
        "move_seq": 0,
        "comments": [],
    }
    _games[g["id"]] = g
    save_game(g)
    advance(g)
    return jsonify(state(g))


@app.get("/api/games")
def api_games():
    games = {}
    for path in sorted(GAMES_DIR.glob("*.json")):
        try:
            record = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        gid = record.get("id") or path.stem
        games[gid] = game_summary(record)
    return jsonify(games)


@app.get("/api/game/<gid>")
def api_get_game(gid):
    g = _games.get(gid)
    if not g:
        record = _load_game_record(gid)
        if record:
            g = _game_from_record(record)
            if g:
                _games[gid] = g
                save_game(g)
    if not g:
        return jsonify({"error": "no such game"}), 404
    advance(g)
    return jsonify(state(g))


@app.get("/api/game/<gid>/stream")
def api_game_stream(gid):
    def gen():
        last = None
        while True:
            g = _games.get(gid)
            if not g:
                record = _load_game_record(gid)
                if record:
                    g = _game_from_record(record)
                    if g:
                        _games[gid] = g
            if not g:
                yield "event: missing\ndata: {}\n\n"
                return
            advance(g)
            payload = json.dumps(state(g), ensure_ascii=False)
            if payload != last:
                last = payload
                yield f"data: {payload}\n\n"
            time.sleep(0.4)

    resp = Response(stream_with_context(gen()), mimetype="text/event-stream")
    resp.headers["Cache-Control"] = "no-cache"
    resp.headers["X-Accel-Buffering"] = "no"
    return resp


@app.post("/api/game/<gid>/move")
def api_move(gid):
    g = _games.get(gid)
    if not g:
        return jsonify({"error": "no such game"}), 404
    if g["status"] != "playing":
        return jsonify({"error": "game over"}), 400
    if current_side(g)["type"] != "human":
        return jsonify({"error": "not your turn"}), 400
    data = request.get_json(force=True, silent=True) or {}
    try:
        move = chess.Move.from_uci(str(data.get("uci", "")))
    except ValueError:
        return jsonify({"error": "bad uci"}), 400
    if move not in g["board"].legal_moves:
        return jsonify({"error": "illegal move"}), 400
    apply_move(g, move)
    advance(g)
    return jsonify(state(g))


if __name__ == "__main__":
    load_bots()
    load_commentators()
    app.run(host="0.0.0.0", port=5001, debug=True, use_reloader=False, threaded=True)
