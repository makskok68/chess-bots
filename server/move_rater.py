"""Анализатор ходов — «движок, который не играет, а смотрит».

Механика классификации как в Chess.com, но по-нашему: Stockfish —
свидетель, не судья. Метка хода определяется ОБЪЕКТИВНОЙ ЦЕНОЙ
(падением процента выигрыша до/после хода), а не фактом совпадения с
советом рыбы. Совпадение с лучшим ходом рыбы — только звание «best»/
«great», и то информационное: ход See, который рыба не увидела, но
который не теряет процент — честный «excellent» или «brilliant».

Метки: brilliant (!!, изумрудный — хорошая жертва), great (!), best (!),
excellent (без знака), inaccuracy (?!), mistake (?), blunder (??),
forced (единственный ход).
"""
import math
import threading

import chess

from server.config import BASE

# Порог падения процента выигрыша (Chess.com-подобные).
WP_BLUNDER = 10.0
WP_MISTAKE = 5.0
WP_INACCURACY = 2.0
WP_GOOD = 2.5          # жертва с потерей не больше этого — brilliant
WP_CLAMP_CP = 1500.0   # оценки дальше климпуем, маты — на ±10000

GLYPH = {
    "brilliant": "!!",
    "great": "!",
    "best": "!",
    "excellent": "",
    "inaccuracy": "?!",
    "mistake": "?",
    "blunder": "??",
    "forced": "",
}


# компакт-формат anal-файла (формат Макса): ход — ключ, глиф — значение:
# {"e4": "!!", "tag": "bri", "sf": "...", "cmt": "..."}. Разворот — expand_tags.
TAG_SHORT = {
    "brilliant": "bri", "great": "gre", "best": "bes", "excellent": "exc",
    "inaccuracy": "inc", "mistake": "mis", "blunder": "blo", "forced": "for",
}
TAG_FULL = {v: k for k, v in TAG_SHORT.items()}
_COMPACT_RESERVED = {"tag", "sf", "cmt"}


def compact_tags(tags):
    out = []
    for t in tags:
        e = {t.get("san", ""): t.get("glyph", ""),
             "tag": TAG_SHORT.get(t["tag"], t["tag"])}
        if t.get("sf"):
            e["sf"] = t["sf"]
        if t.get("fix"):
            e["cmt"] = t["fix"]
        out.append(e)
    return out


def expand_tags(entries):
    out = []
    for e in entries:
        if "san" in e:
            out.append(e)
            continue
        san = next((k for k in e if k not in _COMPACT_RESERVED), "")
        out.append({
            "san": san,
            "tag": TAG_FULL.get(e.get("tag"), e.get("tag")),
            "glyph": e.get(san, ""),
            "drop_wp": 0.0,
            "sf": e.get("sf", ""),
            "fix": e.get("cmt"),
        })
    return out


def _sf_binary():
    import os
    env = os.environ.get("SF_BIN")
    if env:
        return env
    return BASE / "bpy" / "bb" / "stockfish.bb"


def win_pct(cp_white_pov):
    cp = max(-WP_CLAMP_CP, min(WP_CLAMP_CP, cp_white_pov))
    return 50 + 50 * (2 / (1 + math.exp(-0.00368208 * cp)) - 1)


class _Engine:
    """Один живой процесс Stockfish на весь сервер."""

    def __init__(self, movetime_ms=100):
        self.movetime_ms = movetime_ms
        self.lock = threading.Lock()
        self.p = None

    def _start(self):
        import subprocess
        self.p = subprocess.Popen(
            [str(_sf_binary())],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1,
        )
        self._send("uci")
        while True:
            line = self.p.stdout.readline()
            if not line or line.strip() == "uciok":
                break
        self._send("setoption name MultiPV value 2")
        self._send("isready")
        while self.p.stdout.readline().strip() != "readyok":
            pass

    def _send(self, s):
        self.p.stdin.write(s + "\n")
        self.p.stdin.flush()

    def analyse(self, fen):
        """Оценка позиции: (best_move_uci, cp_лучшего, cp_второго, pv_san) —
        для стороны, чей ход. Маты климпуются на ±10000. pv_san — объяснение
        рыбы: первые ходы её главной ветки в SAN."""
        with self.lock:
            if self.p is None:
                self._start()
            self._send(f"position fen {fen}")
            self._send(f"go movetime {self.movetime_ms}")
            best, scores, pv = None, [], []
            while True:
                line = self.p.stdout.readline()
                if not line:
                    raise RuntimeError("stockfish умер")
                if "score cp" in line:
                    cp = int(line.split("score cp ")[1].split()[0])
                    scores.append(cp)
                if "score mate" in line:
                    m = int(line.split("score mate ")[1].split()[0])
                    scores.append(10000 if m > 0 else -10000)
                if " pv " in line and best is None and "multipv 1" in line:
                    best = line.split(" pv ")[1].split()[0]
                    b = chess.Board(fen)
                    for tok in line.split(" pv ")[1].split():
                        try:
                            pv.append(b.san(chess.Move.from_uci(tok)))
                            b.push(chess.Move.from_uci(tok))
                        except (ValueError, chess.IllegalMoveError):
                            break
                        if len(pv) >= 4:
                            break
                if line.startswith("bestmove"):
                    if best is None:
                        best = line.split()[1]
                    return best, scores, pv


_rater = None
_rater_lock = threading.Lock()
# Кеш на полпли: позиция «после» хода N — это позиция «до» хода N+1.
# Второй вызов рыбы на ход становится даром.
_before_cache = {}


def _get_rater():
    global _rater
    with _rater_lock:
        if _rater is None:
            from server.config import RATER_MOVETIME_MS
            _rater = _Engine(RATER_MOVETIME_MS)
        return _rater


def _analyse_cached(fen):
    hit = _before_cache.get(fen)
    if hit is not None:
        return hit
    best, scores, pv = _get_rater().analyse(fen)
    if len(_before_cache) > 64:
        _before_cache.clear()
    _before_cache[fen] = (best, scores, pv)
    return best, scores, pv


VAL = {chess.PAWN: 1, chess.KNIGHT: 3, chess.BISHOP: 3,
       chess.ROOK: 5, chess.QUEEN: 9, chess.KING: 99}

# Лестница ухудшения — вторичка двигает метку только вниз (ловит дремоту
# рыбы). Смягчать её крик вторичка не вправе: у статики нет аргументов
# против тактики, а рыба на укороченном бюджете крик преуменьшает, а не
# выдумывает.
WORSE = {"excellent": "inaccuracy", "best": "inaccuracy",
         "great": "inaccuracy"}


def _opp_mate_in_1(board):
    for m in board.legal_moves:
        board.push(m)
        mate = board.is_checkmate()
        board.pop()
        if mate:
            return True
    return False


def _hanging(board):
    """Наша самая дорогая не-королевская фигура без защиты под боем
    дешёвой, после хода."""
    worst = 0
    for sq, piece in board.piece_map().items():
        if piece.color != board.turn or piece.piece_type == chess.KING:
            continue
        attackers = board.attackers(not board.turn, sq)
        if not attackers:
            continue
        min_att = min((VAL[board.piece_type_at(a)] or 99 for a in attackers),
                      default=99)
        if min_att >= VAL[piece.piece_type]:
            continue
        if board.attackers(board.turn, sq):
            continue
        worst = max(worst, VAL[piece.piece_type])
    return worst


def _secondary(board_before, move, tag, drop, sf_best, sf_why):
    """Вторичный алгоритм правит вердикт рыбы, но только в одну сторону —
    ловит её дремоту на укороченном бюджете: пропущенный мат в 1, повисшая
    фигура, которую рыба объявила нормой. Оспаривать крик рыбы статика не
    может и не пытается."""
    after = board_before.copy()
    after.push(move)
    uci = move.uci()
    note = None

    if after.is_checkmate():
        return tag, None
    if _opp_mate_in_1(after) and tag != "blunder":
        return "blunder", "вторичка: после хода мат в 1, рыба промолчала"

    hang = _hanging(after)
    if (hang >= 5 and drop >= 1.0 and uci != sf_best
            and tag in ("excellent", "best", "great")):
        note = f"вторичка: фигура от {hang} висит без защиты, рыба дремала"
        tag = WORSE[tag]
    return tag, note


def rate_ply(fen_before, uci):
    """Классификация одного хода. Возвращает словарь метки."""
    board = chess.Board(fen_before)
    side_white = board.turn == chess.WHITE
    move = chess.Move.from_uci(uci)
    san = board.san(move)
    mover_type = board.piece_type_at(move.from_square)
    castling = board.is_castling(move)

    legal = list(board.legal_moves)
    if len(legal) <= 1:
        return {"san": san, "tag": "forced", "glyph": "", "drop_wp": 0.0}

    best_uci, scores_before, pv = _analyse_cached(fen_before)
    cp_before = scores_before[0] if scores_before else 0
    cp_second = scores_before[1] if len(scores_before) > 1 else None
    sf_why = " ".join(pv) if pv else "?"

    board.push(move)
    if board.is_game_over():
        # Ход закончил партию: мат — вершина, пат/ничья — как есть.
        tag = "best"
        if board.is_checkmate():
            tag = "brilliant" if _is_sacrifice(chess.Board(fen_before),
                                               move) else "best"
        return {"san": san, "tag": tag, "glyph": GLYPH[tag], "drop_wp": 0.0,
                "sf": sf_why}

    best_after, scores_after, _ = _analyse_cached(board.fen())
    cp_after_opp = scores_after[0] if scores_after else 0

    cp_before_w = cp_before if side_white else -cp_before
    cp_after_w = -cp_after_opp if side_white else cp_after_opp
    drop = win_pct(cp_before_w) - win_pct(cp_after_w)  # + = ходящий терял

    sacrificed = (_is_sacrifice(chess.Board(fen_before), move)
                  and mover_type != chess.KING and not castling
                  and len(legal) > 3)

    if drop >= WP_BLUNDER:
        tag = "blunder"
    elif drop >= WP_MISTAKE:
        tag = "mistake"
    elif drop >= WP_INACCURACY:
        tag = "inaccuracy"
    elif sacrificed and drop <= WP_GOOD and uci == best_uci:
        tag = "brilliant"
    elif (uci == best_uci and cp_second is not None
          and (win_pct(cp_before_w) - win_pct(
              cp_second if side_white else -cp_second)) >= WP_BLUNDER):
        tag = "great"      # единственный хороший ход: второй сильно хуже
    elif uci == best_uci:
        tag = "best"
    else:
        tag = "excellent"

    tag, note = _secondary(chess.Board(fen_before), move, tag, drop,
                           best_uci, sf_why)
    out = {"san": san, "tag": tag, "glyph": GLYPH[tag],
           "drop_wp": round(drop, 2), "sf": sf_why}
    if note:
        out["fix"] = note
    return out


def _is_sacrifice(board, move):
    """Жертва: отдаём материала больше, чем получаем взад. Тихий ход — фигура
    остаётся под боем дешёвой без защиты; взятие — цена жертвы не покрывается
    пешкой + отбитым атакующим. Только факт отдачи — ценность решает падение %."""
    mover_type = board.piece_type_at(move.from_square)
    if mover_type is None:
        return False
    victim_type = board.piece_type_at(move.to_square)
    after = board.copy()
    after.push(move)
    if after.is_game_over():
        return False
    attackers = after.attackers(after.turn, move.to_square)
    min_att = min((after.piece_type_at(sq) or 99 for sq in attackers),
                  default=0)
    if victim_type is not None:
        return victim_type + min_att < mover_type
    if not attackers or min_att >= mover_type:
        return False
    defenders = after.attackers(not after.turn, move.to_square)
    return not defenders


def rate_game(history_san, base_fen=None):
    """Полное вскрытие партии списком меток (для CLI и старых игр)."""
    board = chess.Board(base_fen) if base_fen else chess.Board()
    tags = []
    for san in history_san:
        move = board.parse_san(san)
        tags.append(rate_ply(board.fen(), move.uci()))
        board.push(move)
    return tags


def rate_last_move(g, fen_before, uci):
    """Навесить метку на последний ход живой партии. Тихо сбоит: нет
    рыбы — нет метки, сервер не должен падать из-за украшений."""
    try:
        tag = rate_ply(fen_before, uci)
        g.setdefault("history_tags", []).append(tag)
    except Exception as e:
        print(f"[rater] пропускаю метку: {e}", flush=True)


def annotated_history(g):
    """«от ?? до !!»: ход + знак. Без меток — сырой список."""
    hist = list(g["history_san"])
    tags = g.get("history_tags") or []
    if len(tags) != len(hist):
        return hist
    return [f"{t['san']}{t['glyph']}" for t in tags]
