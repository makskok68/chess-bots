#!/usr/bin/env python3
"""Препаратор See: разбор его партий эталонным Stockfish.

Не Stockfish 2.0 — скальпель. Скрипт проигрывает каждую партию по ходам,
в каждой позиции See спрашивает у эталонного движка лучший ход и оценку,
потом оценивает фактический ход See и считает cp-потерю. По характеру
хода строит догадку, какая личность конвейера на этом узком месте рулила
(PvP-жадина, PvE-развитие, слепота, Risk-риск).

Запуск в корне репозитория (нужны games/*.json):
    python3 tools/analyze_see.py                     # все партии See
    python3 tools/analyze_see.py <gid> [<gid> ...]   # конкретные партии
    python3 tools/analyze_see.py --movetime 800      # точнее и медленнее
    python3 tools/analyze_see.py --out report.md     # сохранить отчёт

Движок: --engine путь; по умолчанию bpy/bb/stockfish.bb (ARM64 SF19 на
телефоне), затем `stockfish` из PATH.
"""
import argparse
import glob
import json
import os
import subprocess
import sys

import chess

MATE_CP = 30000
LOSS_BANDS = (50, 100, 300, 500)


class Engine:
    """Один живой UCI-процесс эталонного движка."""

    def __init__(self, path, movetime_ms):
        self.proc = subprocess.Popen(
            [str(path)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1,
        )
        self.movetime = movetime_ms
        self.name = "?"
        self._send("uci")
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("engine died during uci")
            if line.startswith("id name"):
                self.name = line.split("id name", 1)[1].strip()
            if line.strip() == "uciok":
                break
        self._send("setoption name Hash value 256")
        self._talk("isready")

    def _send(self, cmd):
        self.proc.stdin.write(cmd + "\n")
        self.proc.stdin.flush()

    def _talk(self, cmd):
        self._send(cmd)
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError(f"engine died on: {cmd}")
            if cmd == "uci" and line.strip() == "uciok":
                return
            if cmd == "isready" and line.strip() == "readyok":
                return

    def _score_cp(self, text):
        # score приходит с точки зрения стороны, ходящей в searched-позиции
        if " score cp " in text:
            return int(text.split(" score cp ")[1].split()[0])
        if " score mate " in text:
            n = int(text.split(" score mate ")[1].split()[0])
            return (MATE_CP - abs(n)) * (1 if n > 0 else -1)
        return None

    def analyse(self, moves):
        """Оценка позиции после последовательности ходов (uci-строк).

        Возвращает (bestmove_uci, cp) — cp с точки зрения стороны, чей ход."""
        self._send(f"position startpos moves {' '.join(moves)}")
        self._send(f"go movetime {self.movetime}")
        best, cp = None, None
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("engine died during go")
            s = line.strip()
            if " score " in s and " pv " in s:
                cp = self._score_cp(s)
            if s.startswith("bestmove"):
                parts = s.split()
                best = parts[1] if len(parts) > 1 else None
                break
        return best, cp

    def close(self):
        try:
            self._send("quit")
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


def find_engine(cli_path):
    if cli_path:
        return cli_path
    local = os.path.join("bpy", "bb", "stockfish.bb")
    if os.path.isfile(local) and os.access(local, os.X_OK) and os.path.getsize(local) > 1_000_000:
        return local
    return "stockfish"


def collect_games(args):
    if args.games:
        out = []
        for g in args.games:
            path = g if "/" in g else os.path.join("games", f"{g}.json")
            if not os.path.isfile(path):
                sys.exit(f"нет файла партии: {path}")
            out.append(path)
        return out
    paths = sorted(glob.glob(os.path.join("games", "*.json")))
    return [p for p in paths if _see_side(json.load(open(p, encoding="utf-8")))]


def _see_side(record):
    for side in (record.get("white"), record.get("black")):
        if isinstance(side, dict) and side.get("bot") == "see":
            return side
    return None


def phase_of(board):
    if board.fullmove_number <= 10 and chess.popcount(board.occupied) >= 24:
        return "дебют"
    if chess.popcount(board.occupied) <= 7:
        return "эндшпиль"
    return "миттельшпиль"


def move_tags(board, move):
    """Короткие метки характера хода — «смысл» глазами доски."""
    tags = []
    piece = board.piece_at(move.from_square)
    if board.is_capture(move):
        victim = board.piece_at(move.to_square)
        v = {1: "пешку", 2: "коня", 3: "слона", 4: "ладью", 5: "ферзя"}.get(
            victim.piece_type if victim else 1, "?")
        tags.append(f"взятие ({v})")
    if board.gives_check(move):
        tags.append("шах")
    if board.is_castling(move):
        tags.append("рокировка")
    if move.promotion:
        tags.append("превращение")
    if piece and piece.piece_type in (chess.KNIGHT, chess.BISHOP):
        rank_from = chess.square_rank(move.from_square)
        if (piece.color == chess.WHITE and rank_from == 0) or \
                (piece.color == chess.BLACK and rank_from == 7):
            tags.append("развитие")
    if piece and piece.piece_type == chess.PAWN:
        rank = chess.square_rank(move.to_square)
        if (piece.color == chess.WHITE and rank >= 4) or \
                (piece.color == chess.BLACK and rank <= 3):
            tags.append("пешка вперёд")
    return tags


def hanging_after(board_after, move, side):
    """Оставил ли ход фигуру под боем без защиты на её целевой клетке."""
    if board_after.is_game_over():
        return False
    attackers = board_after.attackers(not side, move.to_square)
    if not attackers:
        return False
    defenders = board_after.attackers(side, move.to_square)
    return not defenders


def ignored_threat(board_before, move, side):
    """Была ли своя фигура под боем без защиты, и ход её не спас."""
    for sq, p in board_before.piece_map().items():
        if p.color != side or sq == move.from_square:
            continue
        if board_before.attackers(not side, sq) and \
                not board_before.attackers(side, sq):
            if move.to_square == sq:
                return False
            return True
    return False


def guess_logic(loss, eval_before, tags, best_tags, board_before, move,
                board_after, side, phase):
    if loss < 100:
        return None
    if eval_before is not None and eval_before <= -(MATE_CP - 2000):
        return "исход уже был решён: на узкое место этот ход не влияет"
    cap = any(t.startswith("взятие") for t in tags)
    if "шах" in tags:
        return "атака ради атаки (PvP): шах засчитан как достижение"
    if cap and hanging_after(board_after, move, side):
        return "жадина (PvP): схватил материал и остался под разменом"
    if cap:
        return "жадина (PvP): взятие заслонило счёт позиций"
    if ignored_threat(board_before, move, side):
        return "слепота: чужая угроза не была увидена"
    if hanging_after(board_after, move, side):
        return "наивность: фигура осталась под боем без защиты"
    if "развитие" in tags and phase == "дебют":
        return "PvE: развитие по плану, пока доска горит"
    if phase == "эндшпиль":
        return "эндшпиль: планёрка не увидела горизонт"
    return "тихий зевок без ясной мотивации"


def analyse_game(path, eng, top):
    record = json.load(open(path, encoding="utf-8"))
    see_spec = _see_side(record)
    see_color = chess.WHITE if record.get("white") == see_spec else chess.BLACK
    opp = record.get("black") if see_color == chess.WHITE else record.get("white")
    opp_name = opp.get("bot", "?") if isinstance(opp, dict) else "?"

    board = chess.Board()
    moves_uci = []
    rows = []
    for ply, san in enumerate(record.get("history_san", []), start=1):
        try:
            move = board.push_san(san)
        except ValueError:
            break
        uci = move.uci()
        # нечётные плеи — ходы белых: анализируем только ходы See
        if (ply % 2 == 1) == (see_color == chess.WHITE):
            board_before = board.copy()
            board_before.pop()
            board_after = board.copy()
            phase = phase_of(board_before)
            side = see_color

            best_uci, s_best = eng.analyse(moves_uci)
            loss, best_san, best_tags = 0, None, []
            if best_uci and best_uci != "(none)":
                if best_uci == uci:
                    loss = 0
                else:
                    _, s_opp = eng.analyse(moves_uci + [uci])
                    if s_best is not None and s_opp is not None:
                        # s_opp — с точки зрения противника; потеря See
                        loss = max(0, s_best + s_opp)
                    try:
                        best_san = board_before.san(chess.Move.from_uci(best_uci))
                        best_tags = move_tags(board_before, chess.Move.from_uci(best_uci))
                    except ValueError:
                        best_san = best_uci
            tags = move_tags(board_before, move)
            logic = guess_logic(loss, s_best, tags, best_tags, board_before,
                                move, board_after, side, phase)
            rows.append({
                "ply": ply, "san": san, "best": best_san,
                "loss": loss, "eval": s_best, "phase": phase, "tags": tags,
                "best_tags": best_tags, "logic": logic,
                "fen": board_before.fen(),
            })
        moves_uci.append(uci)

    return {
        "id": record.get("id", os.path.basename(path)),
        "see_color": "белыми" if see_color == chess.WHITE else "чёрными",
        "opp": opp_name,
        "result": record.get("result", "?"),
        "rows": rows,
        "top": top,
    }


def fmt_loss(v):
    if v >= MATE_CP - 100:
        return "мат-потеря"
    return f"{v}cp"


def render_report(games, engine_name, movetime):
    lines = []
    all_rows = []
    lines.append(f"# Разбор See против эталона ({engine_name}, movetime {movetime}мс)")
    lines.append("")
    for g in games:
        rows = g["rows"]
        all_rows += [(g["id"], r) for r in rows]
        losses = [r["loss"] for r in rows]
        avg = sum(losses) // len(losses) if losses else 0
        bands = {b: sum(1 for l in losses if l >= b) for b in LOSS_BANDS}
        lines.append(f"## {g['id']} — See {g['see_color']} vs {g['opp']} "
                     f"({g['result']})")
        lines.append(f"Ходов See: {len(rows)} | ср. потеря: {avg}cp | "
                     + " | ".join(f">={b}cp: {bands[b]}" for b in LOSS_BANDS))
        lines.append("")
    all_rows.sort(key=lambda x: -x[1]["loss"])
    worst = [x for x in all_rows if x[1]["loss"] >= 100][:20]
    if worst:
        lines.append("## Узкие места (топ по cp-потере)")
        lines.append("")
        for gid, r in worst:
            tags = ", ".join(r["tags"]) or "тихий ход"
            best_line = f"SF: {r['best']}" if r["best"] else "SF: (ход See был лучшим)"
            best_tags = ", ".join(r["best_tags"]) or ""
            lines.append(f"**{gid}, плей {r['ply']}** — See сыграл `{r['san']}`, "
                         f"потеря **{fmt_loss(r['loss'])}** [{r['phase']}]")
            lines.append(f"- See: {tags}")
            if r.get("eval") is not None:
                lines.append(f"- Оценка до хода: {r['eval']}cp")
            lines.append(f"- {best_line}" + (f" ({best_tags})" if best_tags else ""))
            if r["logic"]:
                lines.append(f"- Догадка о логике: {r['logic']}")
            lines.append(f"- FEN: `{r['fen']}`")
            lines.append("")
        by_logic = {}
        for _, r in all_rows:
            if r["logic"]:
                by_logic[r["logic"]] = by_logic.get(r["logic"], 0) + 1
        if by_logic:
            lines.append("## Сводка по догадкам о логике")
            lines.append("")
            for logic, n in sorted(by_logic.items(), key=lambda x: -x[1]):
                lines.append(f"- {n}× {logic}")
            lines.append("")
        by_phase = {}
        for _, r in all_rows:
            by_phase.setdefault(r["phase"], []).append(r["loss"])
        lines.append("## Средняя потеря по фазам")
        lines.append("")
        for phase, losses in by_phase.items():
            lines.append(f"- {phase}: {sum(losses) // len(losses)}cp "
                         f"({len(losses)} ходов)")
        lines.append("")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description="Разбор партий See эталонным Stockfish")
    ap.add_argument("games", nargs="*", help="gid или путь к games/*.json")
    ap.add_argument("--engine", default=None, help="путь к UCI-движку")
    ap.add_argument("--movetime", type=int, default=400, help="мс на оценку позиции")
    ap.add_argument("--out", default=None, help="файл для отчёта (markdown)")
    args = ap.parse_args()

    engine_path = find_engine(args.engine)
    eng = Engine(engine_path, args.movetime)
    name = eng.name

    paths = collect_games(args)
    if not paths:
        sys.exit("нет партий See в games/ — сыграйте против него или передайте gid")
    games = [analyse_game(p, eng, 20) for p in paths]
    eng.close()

    report = render_report(games, name, args.movetime)
    print(report)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(report + "\n")
        print(f"отчёт: {args.out}")


if __name__ == "__main__":
    main()
