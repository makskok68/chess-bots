import json
import random
import re
import time
import uuid

import chess

from server.bots import _bots, _commentators, try_bot_move
from server.config import GAMES_DIR

_games = {}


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


def _annotated(g):
    from server.move_rater import annotated_history
    try:
        hist = g["history_san"]
        for t, san in zip(g.get("history_tags") or [], hist):
            if not t.get("san"):
                t["san"] = san
        return annotated_history(g)
    except Exception:
        return list(g["history_san"])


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
        "history_annotated": _annotated(g),
        "white": g["white"],
        "black": g["black"],
        "status": g["status"],
        "result": g["result"],
        "notices": g["notices"],
        "bot_delay": g["bot_delay"],
        "comment": g.get("last_comment"),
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
    if g.get("history_tags"):
        save_anal(g)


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


def _anal_path(gid):
    return GAMES_DIR / "anal" / f"{gid}.json"


def save_anal(g):
    """Оценщик ходов живёт отдельно от партии: PV рыбы раздувает JSON,
    а партии приходится синхронить каждый ход. Анализ — редкая ручка."""
    dir_ = _anal_path(g["id"]).parent
    dir_.mkdir(parents=True, exist_ok=True)
    from server.move_rater import compact_tags
    record = {
        "id": g["id"],
        "ply": len(g["history_san"]),
        "history_tags": compact_tags(g.get("history_tags") or []),
    }
    path = _anal_path(g["id"])
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(record, ensure_ascii=False), encoding="utf-8")
    tmp.replace(path)


def load_anal(gid):
    if not re.fullmatch(r"[0-9a-f]{8}", str(gid)):
        return None
    path = _anal_path(gid)
    if not path.is_file():
        return None
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def _comment_path(gid):
    return GAMES_DIR / "comment" / f"{gid}.json"


def save_comments(g):
    dir_ = _comment_path(g["id"]).parent
    dir_.mkdir(parents=True, exist_ok=True)
    record = {
        "last_comment": g.get("last_comment"),
        "last_comment_seq": g.get("last_comment_seq", 0),
        "comments": list(g.get("comments") or []),
    }
    path = _comment_path(g["id"])
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(record, ensure_ascii=False), encoding="utf-8")
    tmp.replace(path)


def load_comments(gid):
    if not re.fullmatch(r"[0-9a-f]{8}", str(gid)):
        return None
    path = _comment_path(gid)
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
        "history_tags": [],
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
    saved = load_comments(record["id"])
    if saved:
        g["last_comment"] = saved.get("last_comment")
        g["last_comment_seq"] = saved.get("last_comment_seq", 0)
        g["comments"] = list(saved.get("comments") or [])
    from server.move_rater import expand_tags
    anal = load_anal(record["id"])
    if anal is not None:
        g["history_tags"] = expand_tags(anal.get("history_tags") or [])
    elif record.get("history_tags"):
        g["history_tags"] = expand_tags(record["history_tags"])
        save_anal(g)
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
    from server.commentary import (_GIFT_PIECE_VALUES, _build_context,
                                   spawn_commentator, sugar_mommy)

    b = g["board"]
    fen_before = b.fen()
    uci = move.uci()
    history_before = list(g["history_san"])
    mover_side = b.turn
    mover_spec = g["white"] if mover_side == chess.WHITE else g["black"]

    san = b.san(move)
    g["history_san"].append(san)
    from server.move_rater import rate_last_move
    rate_last_move(g, fen_before, uci)
    captured = b.piece_at(move.to_square)
    prev_capture_val = g.get("cur_capture_val", 0)
    b.push(move)
    g["last_move_at"] = time.time()

    who = mover_spec.get("bot") if mover_spec.get("type") == "bot" else "человек"
    print(f"[game {g['id']}] {(len(g['history_san']) + 1) // 2}. "
          f"{'...' if b.turn else ''}{san} ({who})", flush=True)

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

    t0 = time.perf_counter()
    move = try_bot_move(side["bot"], g["board"])
    bot_ms = (time.perf_counter() - t0) * 1000
    print(f"[game {g['id']}] бот {side['bot']} думал {bot_ms / 1000:.1f}с",
          flush=True)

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
