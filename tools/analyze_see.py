#!/usr/bin/env python3
"""Дуэль показаний: See против эталонного Stockfish на одной партии.

Не суд и не Stockfish 2.0 — перекрёстный допрос. Скрипт проигрывает партию
и в каждой позиции See задаёт один и тот же вопрос обоим:

  - Stockfish: лучший ход, оценка, PV («почему» — строкой варианта);
  - See: его ход, его собственная оценка и ветка конвейера (SEE_DBG),
    заодно его чтение абонента (psych-профиль).

Потом сравнивает показания: рукопожатие (ходы совпали), расхождение
(cp-потеря по шкале SF) и «проверку временем» — See может выглядеть
непонятным, но через пару плей SF сам передумает и согласится. Шкалы
оценок у движков свои и несопоставимы, поэтому сравниваются ходы и
аргументы, а не числа друг с другом.

Запуск в корне репозитория (нужны games/*.json):
    python3 tools/analyze_see.py                     # все партии See
    python3 tools/analyze_see.py <gid> [--out r.md]  # конкретная партия
    python3 tools/analyze_see.py --movetime 400      # SF точнее
    python3 tools/analyze_see.py --see-movetime 5000 # See с полным бюджетом

Движки: --engine (SF; по умолчанию bpy/bb/stockfish.bb, затем PATH) и
--see-engine (по умолчанию bpy/bb/see.bb, затем c/see/see).
"""
import argparse
import glob
import json
import os
import re
import subprocess
import sys

import chess

sys.path.insert(0, str(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
from server.jsonio import read_json

MATE_CP = 30000
LOSS_BANDS = (50, 100, 300, 500)
VINDICATE_PLIES = (2, 4, 6)


class Stockfish:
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
                raise RuntimeError("эталон умер при uci")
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
                raise RuntimeError(f"эталон умер на: {cmd}")
            if cmd == "uci" and line.strip() == "uciok":
                return
            if cmd == "isready" and line.strip() == "readyok":
                return

    @staticmethod
    def _score_cp(text):
        if " score cp " in text:
            return int(text.split(" score cp ")[1].split()[0])
        if " score mate " in text:
            n = int(text.split(" score mate ")[1].split()[0])
            return (MATE_CP - abs(n)) * (1 if n > 0 else -1)
        return None

    def analyse(self, moves):
        """Оценка позиции после ходов: (bestmove, cp, pv_uci).

        cp и pv — с точки зрения стороны, чей ход."""
        self._send(f"position startpos moves {' '.join(moves)}")
        self._send(f"go movetime {self.movetime}")
        best, cp, pv = None, None, []
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("эталон умер во время go")
            s = line.strip()
            if " score " in s and " pv " in s:
                cp = self._score_cp(s)
                try:
                    pv = s.split(" pv ")[1].split()
                except IndexError:
                    pv = []
            if s.startswith("bestmove"):
                parts = s.split()
                best = parts[1] if len(parts) > 1 else None
                break
        return best, cp, pv

    def close(self):
        try:
            self._send("quit")
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


class SeeWitness:
    """Допрошенный See: UCI-процесс с SEE_DBG=1."""

    def __init__(self, path, movetime_ms):
        env = dict(os.environ, SEE_DBG="1")
        self.proc = subprocess.Popen(
            [str(path)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1, env=env,
        )
        self.movetime = movetime_ms
        self.name = "See"
        self._send("uci")
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("See умер при uci")
            if line.strip() == "uciok":
                break
        self._talk("isready")

    def _send(self, cmd):
        self.proc.stdin.write(cmd + "\n")
        self.proc.stdin.flush()

    def _talk(self, cmd):
        self._send(cmd)
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError(f"See умер на: {cmd}")
            if cmd == "isready" and line.strip() == "readyok":
                return

    def testify(self, moves):
        """Показания See в позиции: ход, своя оценка, ветка, psych."""
        self._send(f"position startpos moves {' '.join(moves)}")
        self._send(f"go movetime {self.movetime}")
        best, own_cp = None, None
        psych, branches, pick_src = [], [], None
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("See умер во время go")
            s = line.strip()
            if s.startswith("info string psych:"):
                psych.append(s[len("info string psych:"):].strip())
            elif s.startswith("dbg line "):
                try:
                    body = s.split(" score ", 1)[1]
                    score = int(body.split(" ", 1)[0])
                    src = None
                    m = re.search(r" src (\S+)", body.split(" : ", 1)[0])
                    if m:
                        src = m.group(1)
                    seq = body.split(" : ", 1)[1].split() if " : " in body else []
                    branches.append((score, seq, src))
                except (ValueError, IndexError):
                    pass
            elif s.startswith("dbg pick "):
                try:
                    pick_src = s.split(" src ", 1)[1].strip()
                except IndexError:
                    pass
            elif " score cp " in s:
                try:
                    own_cp = int(s.split(" score cp ")[1].split()[0])
                except (ValueError, IndexError):
                    pass
            elif s.startswith("bestmove"):
                parts = s.split()
                best = parts[1] if len(parts) > 1 else None
                break
        branch, branch_score, branch_src = None, None, None
        for score, seq, src in branches:
            if seq and seq[0] == best:
                branch, branch_score, branch_src = seq, score, src
                break
        return {
            "move": best, "own_cp": own_cp, "psych": psych,
            "branch": branch, "branch_score": branch_score,
            "author": pick_src or branch_src,
            "n_branches": len(branches),
        }

    def newgame(self):
        self._send("ucinewgame")
        self._talk("isready")

    def close(self):
        try:
            self._send("quit")
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


def find_engine(cli, candidates, what):
    if cli:
        return cli
    for c in candidates:
        if os.path.isfile(c) and os.access(c, os.X_OK) and os.path.getsize(c) > 500_000:
            return c
    sys.exit(f"не найден {what}: передайте через флаг или положите по пути "
             f"{' / '.join(candidates)}")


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
    return [p for p in paths if _see_side(read_json(p))]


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


def pv_tags(board, pv_uci):
    """Аргументация SF: что происходит в его главном варианте."""
    tags = []
    b = board.copy()
    mat_gain = 0
    vals = {1: 1, 2: 3, 3: 3, 4: 5, 5: 9}
    for i, u in enumerate(pv_uci[:8]):
        try:
            m = chess.Move.from_uci(u)
        except ValueError:
            break
        if m not in b.legal_moves:
            break
        mover_is_sf_side = (i % 2 == 0)
        if b.is_capture(m):
            victim = b.piece_at(m.to_square)
            v = vals.get(victim.piece_type if victim else 1, 0)
            if mover_is_sf_side:
                mat_gain += v
            else:
                mat_gain -= v
            if i == 0:
                tags.append(f"берёт {v}cp материала")
        if b.gives_check(m) and i == 0:
            tags.append("шах")
        b.push(m)
    if mat_gain >= 2:
        tags.append(f"вариант выигрывает ~{mat_gain} материала")
    elif mat_gain <= -2:
        tags.append(f"вариант отдаёт ~{-mat_gain} материала")
    if tags:
        return ", ".join(tags)
    return "тихое улучшение позиции"


def fmt_cp(v):
    if v is None:
        return "?"
    if v >= MATE_CP - 100:
        return f"мат {MATE_CP - v}"
    if v <= -(MATE_CP - 100):
        return f"-мат {MATE_CP + v}"
    return f"{v:+d}cp"


def analyse_game(path, sf, see, args):
    record = read_json(path)
    see_spec = _see_side(record)
    see_color = chess.WHITE if record.get("white") == see_spec else chess.BLACK
    opp = record.get("black") if see_color == chess.WHITE else record.get("white")
    opp_name = opp.get("bot", "?") if isinstance(opp, dict) else "?"

    board = chess.Board()
    sans = record.get("history_san", [])
    # Пас 1: SF по всем позициям (для потерь и проверки временем).
    series = []
    for i, san in enumerate(sans):
        hist = [m.uci() for m in board.move_stack]
        best, cp, pv = sf.analyse(hist)
        series.append({"best": best, "cp": cp, "pv": pv, "san": san})
        board.push_san(san)
    if len(series) != len(sans):
        series = series[:len(sans)]

    # Пас 2: допрос See на его ходах.
    see.newgame()
    board = chess.Board()
    rows = []
    for ply, san in enumerate(sans, start=1):
        hist = [m.uci() for m in board.move_stack]
        if (ply % 2 == 1) == (see_color == chess.WHITE):
            st = see.testify(hist)
            s = series[ply - 1]
            board_before = board.copy()
            sf_best_san = None
            if s["best"] and s["best"] != "(none)":
                try:
                    sf_best_san = board_before.san(chess.Move.from_uci(s["best"]))
                except ValueError:
                    sf_best_san = s["best"]
            # cp после хода See = минус оценка следующей позиции (ход противнику)
            cp_after = None
            if ply < len(series) and series[ply]["cp"] is not None:
                cp_after = -series[ply]["cp"]
            handshake = bool(s["best"] and s["best"] == st["move"])
            loss = None
            if handshake:
                loss = 0
            elif s["cp"] is not None and cp_after is not None:
                loss = max(0, s["cp"] - cp_after)
            # проверка временем: SF оценка через 2/4/6 плей (в шкале See)
            later = {}
            for k in VINDICATE_PLIES:
                j = ply - 1 + k
                if j < len(series) and series[j]["cp"] is not None:
                    later[k] = series[j]["cp"] * (1 if k % 2 == 0 else -1)
            rows.append({
                "ply": ply, "san": san, "phase": phase_of(board_before),
                "sf_best": sf_best_san, "sf_cp": s["cp"], "sf_pv": s["pv"],
                "cp_after": cp_after, "loss": loss, "later": later,
                "handshake": handshake,
                "see": st, "fen": board_before.fen(),
            })
        try:
            board.push_san(san)
        except ValueError:
            break
    return {
        "id": record.get("id", os.path.basename(path)),
        "see_color": "белыми" if see_color == chess.WHITE else "чёрными",
        "opp": opp_name,
        "result": record.get("result", "?"),
        "rows": rows,
    }


def render_report(games, sf_name, args):
    lines = []
    lines.append(f"# Дуэль показаний: See vs {sf_name} "
                 f"(SF movetime {args.movetime}мс, See movetime "
                 f"{args.see_movetime}мс)")
    lines.append("")
    all_rows = []
    for g in games:
        rows = g["rows"]
        all_rows += [(g["id"], r) for r in rows]
        losses = [r["loss"] for r in rows if r["loss"] is not None]
        hands = sum(1 for r in rows if r["handshake"])
        bands = {b: sum(1 for l in losses if l >= b) for b in LOSS_BANDS}
        lines.append(f"## {g['id']} — See {g['see_color']} vs {g['opp']} "
                     f"({g['result']})")
        avg = (sum(losses) // len(losses)) if losses else 0
        lines.append(f"Ходов See: {len(rows)} | рукопожатий с SF: {hands} | "
                     f"ср. потеря: {avg}cp | "
                     + " | ".join(f">={b}cp: {bands[b]}" for b in LOSS_BANDS))
        lines.append("")
        for r in rows:
            see = r["see"]
            hands_mark = "— рукопожатие с SF" if r["handshake"] else ""
            author = r["see"].get("author")
            lines.append(f"**плей {r['ply']} [{r['phase']}]** — See: "
                         f"`{r['san']}` | SF: `{r['sf_best'] or '?'}` "
                         f"({fmt_cp(r['sf_cp'])}) {hands_mark}"
                         + (f" — автор: {author}" if author else "").rstrip())
            if see["own_cp"] is not None:
                lines.append(f"- See о позиции: {see['own_cp']}cp "
                             f"(своя шкала), веток в конвейере: "
                             f"{see['n_branches']}")
            if see["branch"]:
                b = chess.Board(r["fen"])
                seq = []
                for u in see["branch"][:6]:
                    try:
                        m = chess.Move.from_uci(u)
                        if m not in b.legal_moves:
                            break
                        seq.append(b.san(m))
                        b.push(m)
                    except ValueError:
                        break
                lines.append(f"- Ветка See: {' '.join(seq)} "
                             f"(её оценка {see['branch_score']})")
            for p in see["psych"]:
                lines.append(f"- Psych: {p}")
            if r["loss"] is not None:
                after = f"после хода {fmt_cp(r['cp_after'])}"
                v = ", ".join(f"+{k} плей: {fmt_cp(c)}" for k, c in
                              sorted(r["later"].items()))
                lines.append(f"- Потеря: {r['loss']}cp ({after}; {v})")
                if r["loss"] >= 150 and r["later"]:
                    best_later = max(r["later"].values())
                    if r["sf_cp"] is not None and best_later >= r["sf_cp"] - 30:
                        lines.append("- Вердикт: **выдержала проверку "
                                     "временем — SF передумал**")
                    elif best_later is not None and \
                            best_later > r["sf_cp"] - r["loss"] // 2:
                        lines.append("- Вердикт: частично оправдана "
                                     "последующими ходами")
            lines.append("")
    # Сводка
    div = [x for x in all_rows if x[1]["loss"] is not None and x[1]["loss"] >= 100]
    if div:
        lines.append("## Крупные расхождения (потеря >= 100cp)")
        lines.append("")
        for gid, r in sorted(div, key=lambda x: -x[1]["loss"])[:15]:
            lines.append(f"- **{gid}, плей {r['ply']}**: See `{r['san']}` "
                         f"vs SF `{r['sf_best'] or '?'}` — {r['loss']}cp "
                         f"[{r['phase']}]")
        lines.append("")
    vind = [x for x in all_rows if x[1]["loss"] is not None and
            x[1]["loss"] >= 150 and x[1]["later"] and
            max(x[1]["later"].values()) >= (x[1]["sf_cp"] or 0) - 30]
    if vind:
        lines.append("## Странно, но работает (SF передумал позже)")
        lines.append("")
        for gid, r in vind[:10]:
            k, cp = max(r["later"].items(), key=lambda x: x[1])
            lines.append(f"- **{gid}, плей {r['ply']}**: `{r['san']}` выглядело "
                         f"на {r['loss']}cp хуже, но через {k} плей SF видит "
                         f"{fmt_cp(cp)}")
        lines.append("")
    authors = {}
    for _, r in all_rows:
        a = r["see"].get("author") or "неизвестно"
        authors[a] = authors.get(a, 0) + 1
    if authors:
        total = sum(authors.values())
        lines.append("## Авторство ходов (кто положил первый ход выбранной ветки)")
        lines.append("")
        for a, n in sorted(authors.items(), key=lambda kv: -kv[1]):
            pct = round(100 * n / total)
            lines.append(f"- {a}: {n} ходов ({pct}%)")
        lines.append("")
    by_phase = {}
    for _, r in all_rows:
        if r["loss"] is not None:
            by_phase.setdefault(r["phase"], []).append(r["loss"])
    if by_phase:
        lines.append("## Средняя потеря по фазам (шкала SF)")
        lines.append("")
        for phase, losses in by_phase.items():
            lines.append(f"- {phase}: {sum(losses) // len(losses)}cp "
                         f"({len(losses)} ходов)")
        lines.append("")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(
        description="Дуэль показаний: See против эталонного Stockfish")
    ap.add_argument("games", nargs="*", help="gid или путь к games/*.json")
    ap.add_argument("--engine", default=None, help="путь к SF (эталон)")
    ap.add_argument("--see-engine", default=None, help="путь к See")
    ap.add_argument("--movetime", type=int, default=250, help="мс на оценку SF")
    ap.add_argument("--see-movetime", type=int, default=2000,
                    help="мс бюджета See на ход (в партиях сервер даёт 5000)")
    ap.add_argument("--out", default=None, help="файл для отчёта (markdown)")
    args = ap.parse_args()

    sf_path = find_engine(args.engine,
                          ["bpy/bb/stockfish.bb", "/usr/games/stockfish"],
                          "эталонный Stockfish")
    see_path = find_engine(args.see_engine, ["bpy/bb/see.bb", "c/see/see"],
                           "движок See")
    sf = Stockfish(sf_path, args.movetime)
    see = SeeWitness(see_path, args.see_movetime)

    paths = collect_games(args)
    if not paths:
        sys.exit("нет партий See в games/ — сыграйте против него или передайте gid")
    games = [analyse_game(p, sf, see, args) for p in paths]
    sf.close()
    see.close()

    report = render_report(games, sf.name, args)
    print(report)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(report + "\n")
        print(f"отчёт: {args.out}")


if __name__ == "__main__":
    main()
