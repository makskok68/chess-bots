import random
import sys
import threading

import chess

from server.bots import _commentators
from server.config import HTML_DIR
from server.games import add_notice, finish, save_comments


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
        save_comments(g)


def spawn_commentator(g, seq, fen_before, uci, history_before, mover_side, mover_spec, ctx):
    threading.Thread(
        target=_commentator_worker,
        args=(g, seq, fen_before, uci, history_before, mover_side, mover_spec, ctx),
        daemon=True,
    ).start()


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
    save_comments(g)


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
