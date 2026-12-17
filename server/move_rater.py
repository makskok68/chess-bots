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
        """Оценка позиции: (best_move_uci, cp_лучшего, cp_второго) — для
        стороны, чей ход. Маты климпуются на ±10000."""
        with self.lock:
            if self.p is None:
                self._start()
            self._send(f"position fen {fen}")
            self._send(f"go movetime {self.movetime_ms}")
            best, scores = None, []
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
                if line.startswith(" pv ") or " pv " in line:
                    if best is None and "multipv 1" in line:
                        best = line.split(" pv ")[1].split()[0]
                if line.startswith("bestmove"):
                    if best is None:
                        best = line.split()[1]
                    return best, scores


_rater = None
_rater_lock = threading.Lock()


def _get_rater():
    global _rater
    with _rater_lock:
        if _rater is None:
            from server.config import RATER_MOVETIME_MS
            _rater = _Engine(RATER_MOVETIME_MS)
        return _rater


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

    eng = _get_rater()
    best_uci, scores_before = eng.analyse(fen_before)
    cp_before = scores_before[0] if scores_before else 0
    cp_second = scores_before[1] if len(scores_before) > 1 else None

    board.push(move)
    if board.is_game_over():
        # Ход закончил партию: мат — вершина, пат/ничья — как есть.
        tag = "best"
        if board.is_checkmate():
            tag = "brilliant" if _is_sacrifice(chess.Board(fen_before),
                                               chess.Move.from_uci(uci)) else "best"
        return {"san": san, "tag": tag, "glyph": GLYPH[tag], "drop_wp": 0.0}

    best_after, scores_after = eng.analyse(board.fen())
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
    elif sacrificed and drop <= WP_GOOD:
        tag = "brilliant"
    elif (uci == best_uci and cp_second is not None
          and (win_pct(cp_before_w) - win_pct(
              cp_second if side_white else -cp_second)) >= WP_BLUNDER):
        tag = "great"      # единственный хороший ход: второй сильно хуже
    elif uci == best_uci:
        tag = "best"
    else:
        tag = "excellent"
    return {"san": san, "tag": tag, "glyph": GLYPH[tag],
            "drop_wp": round(drop, 2)}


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
    attackers = after.attackers(not after.turn, move.to_square)
    min_att = min((after.piece_type_at(sq) or 99 for sq in attackers),
                  default=0)
    if victim_type is not None:
        return victim_type + min_att < mover_type
    if not attackers or min_att >= mover_type:
        return False
    defenders = after.attackers(after.turn, move.to_square)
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
