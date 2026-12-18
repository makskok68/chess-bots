"""Extra Hard — 7-ply alpha-beta с branch=7, непредсказуемостью и
двойным риск-фильтром.

Видит форсированные линии на 7 полуходов. На каждом ply перебирает
7 лучших ходов (сортировка MVV-LVA: жертва дорогая — атакующий дешёвый).
Непредсказуемость та же, что у Hard, но вес выше.

Риск-система та же (score_risk с непредсказуемостью внутри), но фильтр
двойной — философия та же, мощнее, вторая ступень на базе резервного
Medium:
  * сырый риск <= LIMIT (4096) — потолок, как и было;
  * сырые риски всех ходов позиции нормируются в шкалу 0..100
    (спокойный ход → 0, самый дикий → 100), и RISK_BAR=90 срезает
    верхние ~10% самых рискованных ходов до альфа-беты.

⚠️ ВНИМАНИЕ: 7-ply в Python — это секунды на ход в миттельшпиле.
При bot_delay=0 партия будет думать столько же. Это нормально.
"""

import heapq
import random

import chess

NAME = "Extra Hard"
LEVEL = "hard"

LIMIT = 4096
RISK_BAR = 90
DEPTH = 7
BRANCH = 7
UNPRED_WEIGHT = 15
INF = 10**9
MATE_SCORE = 90000

PIECE_IMPORTANCE = {
    chess.PAWN: 1, chess.KNIGHT: 3, chess.BISHOP: 3,
    chess.ROOK: 5, chess.QUEEN: 9, chess.KING: 100,
}

PIECE_VALUES = {
    chess.PAWN: 100, chess.KNIGHT: 320, chess.BISHOP: 330,
    chess.ROOK: 500, chess.QUEEN: 900, chess.KING: 20000,
}

CENTER_SQUARES = {
    chess.D4, chess.D5, chess.E4, chess.E5,
    chess.C4, chess.C5, chess.F4, chess.F5,
}

CASTLE_UCIS = {"e1g1", "e1c1", "e8g8", "e8c8"}

PST_BONUS = {
    chess.PAWN: 10, chess.KNIGHT: 25, chess.BISHOP: 20,
    chess.ROOK: 10, chess.QUEEN: 15, chess.KING: 0,
}


def pst_bonus(piece_type, sq):
    if piece_type == chess.KING:
        return 0
    bonus = 0
    if sq in CENTER_SQUARES:
        bonus += PST_BONUS[piece_type]
    if piece_type == chess.PAWN:
        file = chess.square_file(sq)
        rank = chess.square_rank(sq)
        if file in (0, 7):
            bonus -= 10
        bonus += (rank if rank <= 3 else 7 - rank) * 5
    return bonus


_PST = {
    pt: [0 if pt == chess.KING else pst_bonus(pt, sq) for sq in range(64)]
    for pt in PIECE_VALUES
}


def eval_material(board):
    score = 0
    for sq, piece in board.piece_map().items():
        t = piece.piece_type
        val = PIECE_VALUES[t] + _PST[t][sq]
        if piece.color == chess.WHITE:
            score += val
        else:
            score -= val
    return score


def _unpredictability_raw(board):
    count = 0
    for m in board.legal_moves:
        if board.is_capture(m) or board.gives_check(m):
            count += 1
    return count


def unpredictability(board_after, weight=UNPRED_WEIGHT):
    return (_unpredictability_raw(board_after) * weight) // 2


def score_risk(board, move):
    piece = board.piece_at(move.from_square)
    if piece is None:
        return LIMIT
    imp = PIECE_IMPORTANCE[piece.piece_type]
    score = 0

    test = board.copy(stack=False)
    test.push(move)

    attackers = test.attackers(not board.turn, move.to_square)
    if attackers:
        defenders = test.attackers(board.turn, move.to_square)
        if not defenders:
            score += imp * 4
        else:
            cheapest = min(PIECE_IMPORTANCE[test.piece_at(a).piece_type] for a in attackers)
            if imp > cheapest:
                score += (imp - cheapest) * 2
            else:
                score += 1

    captured = board.piece_at(move.to_square)
    if captured:
        score -= PIECE_IMPORTANCE[captured.piece_type]

    for sq, p in test.piece_map().items():
        if p.color == board.turn or p.piece_type == chess.KING:
            continue
        if test.attackers(board.turn, sq):
            score -= max(1, PIECE_IMPORTANCE[p.piece_type] // 2)

    if piece.piece_type == chess.QUEEN and board.fullmove_number < 8:
        score += 3
    if move.uci() in CASTLE_UCIS:
        score -= 3
    if move.to_square in CENTER_SQUARES:
        score -= 1
    if piece.piece_type in (chess.KNIGHT, chess.BISHOP) and board.fullmove_number <= 5:
        home = 0 if board.turn == chess.WHITE else 7
        if chess.square_rank(move.from_square) == home:
            score -= 2

    score += unpredictability(test)
    return max(0, score)


def scale_risks(raws):
    """Шкала резервного Medium: 0 — самый спокойный ход позиции,
    100 — самый рискованный."""
    lo, hi = min(raws), max(raws)
    if hi == lo:
        return [0] * len(raws)
    return [round((r - lo) * 100 / (hi - lo)) for r in raws]


def _mvv_lva(board, move):
    """MVV-LVA: дорогая жертва — дешёвый атакующий. Без push, быстро."""
    victim = board.piece_at(move.to_square)
    if victim is None:
        if move.promotion:
            return PIECE_VALUES[move.promotion]
        return 0
    attacker = board.piece_at(move.from_square)
    v = PIECE_VALUES[victim.piece_type]
    a = PIECE_VALUES[attacker.piece_type] if attacker else 0
    s = v * 10 - a
    if board.gives_check(move):
        s += 100000
    return s


def _ordered_top(board, moves, n):
    scored = [(_mvv_lva(board, m), m) for m in moves]
    return [m for _, m in heapq.nlargest(n, scored, key=lambda x: x[0])]


_tt_cache = {}


def _alpha_beta(board, perspective, depth, alpha, beta):
    if board.is_checkmate():
        return -MATE_SCORE if board.turn == perspective else MATE_SCORE
    if board.is_stalemate():
        return 0
    if depth == 0:
        k0 = (board._transposition_key(), 0)
        value = _tt_cache.get(k0)
        if value is None:
            value = eval_material(board) * (1 if perspective == chess.WHITE else -1)
            _tt_cache[k0] = value
        return value
    if board.is_insufficient_material():
        return 0

    key = (board._transposition_key(), depth, alpha, beta)
    cached = _tt_cache.get(key)
    if cached is not None:
        return cached

    legal = list(board.legal_moves)
    moves = legal if board.is_check() else _ordered_top(board, legal, BRANCH)

    if board.turn == perspective:
        best = -INF
        for m in moves:
            board.push(m)
            v = _alpha_beta(board, perspective, depth - 1, alpha, beta)
            board.pop()
            if v > best:
                best = v
            if best > alpha:
                alpha = best
            if alpha >= beta:
                break
        value = best
    else:
        worst = INF
        for m in moves:
            board.push(m)
            v = _alpha_beta(board, perspective, depth - 1, alpha, beta)
            board.pop()
            if v < worst:
                worst = v
            if worst < beta:
                beta = worst
            if alpha >= beta:
                break
        value = worst

    _tt_cache[key] = value
    return value


def pick_move(fen):
    board = chess.Board(fen)
    legal = list(board.legal_moves)
    if not legal:
        return None

    _tt_cache.clear()

    our_color = board.turn
    raws = [score_risk(board, m) for m in legal]
    risks = scale_risks(raws)

    allowed = [
        (m, raw, norm)
        for m, raw, norm in zip(legal, raws, risks)
        if raw <= LIMIT and norm <= RISK_BAR
    ]
    if not allowed:
        allowed = sorted(zip(legal, raws, risks), key=lambda t: t[1])[:5]

    scored = []
    best = -INF
    for m, raw, norm in allowed:
        test = board.copy(stack=False)
        test.push(m)
        if test.is_checkmate():
            strength = MATE_SCORE
        else:
            alpha = best - 21 if best > -INF else -INF
            strength = _alpha_beta(test, our_color, DEPTH - 1, alpha, INF)
            if strength <= alpha:
                continue
        scored.append((m, norm, strength))
        if strength > best:
            best = strength
    top = [t for t in scored if t[2] >= best - 20]
    top.sort(key=lambda t: t[1])
    pool = top[:max(1, len(top) // 2)]
    return random.choice(pool)[0].uci()
