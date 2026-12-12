#!/usr/bin/env python3
"""Test-N probe: прогоняет всех .bpy-ботов по набору позиций.

Лежит в подпапке bpy/tests/, поэтому сервер (glob bpy/*.bpy) его не грузит
и он ни с чем не конфликтует.

Проверяет: легальность хода, мат в 1, бесплатное взятие ферзя,
взятие на проходе, превращение, выход из шаха, время на ход,
разброс ходов и короткий self-play.

Запуск:
  python3 bpy/tests/testn_probe.py
  python3 bpy/tests/testn_probe.py easy medium
  python3 bpy/tests/testn_probe.py --timeout 20
"""

import argparse
import importlib.util
import json
import signal
import time
from importlib.machinery import SourceFileLoader
from pathlib import Path

import chess

ROOT = Path(__file__).resolve().parents[2]
BOTS_DIR = ROOT / "bpy"
REPORT = Path(__file__).resolve().parent / "report.json"
START = chess.STARTING_FEN

POSITIONS = [
    ("start",      START,                               None),
    ("mate-in-1",  "6k1/5ppp/8/8/8/8/8/R6K w - - 0 1",  "mate"),
    ("free-queen", "4k3/8/8/3q4/8/8/8/3RK3 w - - 0 1",  "capture:d5"),
    ("en-passant", "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "ep"),
    ("promotion",  "4k3/P7/8/8/8/8/8/4K3 w - - 0 1",    "promo"),
    ("in-check",   "4k3/8/8/8/8/8/8/r3K3 w - - 0 1",    None),
    ("endgame",    "4k3/8/8/8/8/8/8/R3K3 w - - 0 1",    None),
]


class Timeout(Exception):
    pass


def _on_alarm(signum, frame):
    raise Timeout()


signal.signal(signal.SIGALRM, _on_alarm)


def load_bot(path):
    name = "probe_" + path.stem.replace("-", "_")
    spec = importlib.util.spec_from_file_location(
        name, str(path), loader=SourceFileLoader(name, str(path)))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def call_bot(mod, fen, timeout):
    signal.setitimer(signal.ITIMER_REAL, timeout)
    t0 = time.perf_counter()
    try:
        move = mod.pick_move(fen)
    finally:
        signal.setitimer(signal.ITIMER_REAL, 0)
    return move, time.perf_counter() - t0


def check(fen, move):
    board = chess.Board(fen)
    if move is None:
        return False, "None"
    try:
        m = chess.Move.from_uci(str(move).strip())
    except ValueError:
        return False, "bad uci: %r" % (move,)
    if m not in board.legal_moves:
        return False, "illegal: %s" % m.uci()
    return True, m.uci()


def check_expect(fen, move, expect):
    ok, note = check(fen, move)
    if not ok or expect is None:
        return ok, note
    board = chess.Board(fen)
    m = chess.Move.from_uci(note)
    if expect == "mate":
        board.push(m)
        return board.is_checkmate(), ("mate" if board.is_checkmate() else "no mate (%s)" % note)
    if expect.startswith("capture:"):
        sq = chess.parse_square(expect.split(":")[1])
        return (m.to_square == sq), ("took queen" if m.to_square == sq else "missed (%s)" % note)
    if expect == "ep":
        return (m.uci() == "e5d6"), ("e.p. ok" if m.uci() == "e5d6" else "no e.p. (%s)" % note)
    if expect == "promo":
        return (m.promotion is not None), ("promo ok" if m.promotion else "no promo (%s)" % note)
    return ok, note


def probe(path, timeout, selfplay_plies=8, selfplay_budget=25.0):
    rec = {"key": path.stem, "name": path.stem, "positions": {},
           "errors": [], "avg_ms": None, "max_ms": 0.0,
           "distinct_start": 0, "selfplay": 0}
    try:
        mod = load_bot(path)
        rec["name"] = getattr(mod, "NAME", path.stem)
        rec["level"] = getattr(mod, "LEVEL", "?")
    except Exception as e:
        rec["errors"].append("load: %s: %s" % (type(e).__name__, e))
        return rec

    times = []
    for label, fen, expect in POSITIONS:
        try:
            move, dt = call_bot(mod, fen, timeout)
            times.append(dt)
            rec["max_ms"] = max(rec["max_ms"], dt * 1000)
            ok, note = check_expect(fen, move, expect)
            rec["positions"][label] = {"ok": ok, "note": note, "ms": round(dt * 1000, 1)}
        except Timeout:
            rec["errors"].append("%s: timeout >%ss" % (label, timeout))
            rec["positions"][label] = {"ok": False, "note": "timeout", "ms": timeout * 1000}
            break
        except Exception as e:
            rec["errors"].append("%s: %s: %s" % (label, type(e).__name__, e))
            rec["positions"][label] = {"ok": False, "note": type(e).__name__, "ms": 0}
            break

    if times:
        rec["avg_ms"] = round(sum(times) / len(times) * 1000, 1)

    try:
        n = 3 if (rec["avg_ms"] or 0) < 500 else 1
        seen = set()
        for _ in range(n):
            mv, _ = call_bot(mod, START, timeout)
            seen.add(str(mv))
        rec["distinct_start"] = len(seen)
    except Exception as e:
        rec["errors"].append("randomness: %s: %s" % (type(e).__name__, e))

    try:
        board = chess.Board()
        used = 0.0
        while rec["selfplay"] < selfplay_plies and not board.is_game_over():
            if used > selfplay_budget:
                break
            mv, dt = call_bot(mod, board.fen(), timeout)
            used += dt
            m = chess.Move.from_uci(str(mv))
            if m not in board.legal_moves:
                rec["errors"].append("selfplay: illegal %s" % m.uci())
                break
            board.push(m)
            rec["selfplay"] += 1
    except Timeout:
        rec["errors"].append("selfplay: timeout")
    except Exception as e:
        rec["errors"].append("selfplay: %s: %s" % (type(e).__name__, e))

    return rec


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bots", nargs="*", help="ключи ботов (по умолчанию все)")
    ap.add_argument("--timeout", type=float, default=30.0)
    ap.add_argument("--out", default=str(REPORT))
    args = ap.parse_args()

    paths = sorted(BOTS_DIR.glob("*.bpy"))
    if args.bots:
        sel = set(args.bots)
        paths = [p for p in paths if p.stem in sel]
    if not paths:
        print("нечего прогонять")
        return 1

    records = []
    print("%-14s %-17s %-7s %5s %8s %8s %3s %3s  %s" % (
        "bot", "name", "lvl", "pos", "avg ms", "max ms", "rnd", "sp", "notes"))
    print("-" * 96)
    for p in paths:
        r = probe(p, args.timeout)
        records.append(r)
        total = len(r["positions"])
        ok = sum(1 for v in r["positions"].values() if v["ok"])
        notes = "; ".join(r["errors"]) if r["errors"] else "ok"
        print("%-14s %-17s %-7s %2d/%-2d %8s %8.1f %3d %3d  %s" % (
            r["key"], str(r["name"])[:17], str(r.get("level", "?")), ok, total,
            str(r["avg_ms"]), r["max_ms"], r["distinct_start"], r["selfplay"], notes[:40]))

    Path(args.out).write_text(json.dumps(records, ensure_ascii=False, indent=2),
                              encoding="utf-8")
    print("\nотчёт: %s" % args.out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
