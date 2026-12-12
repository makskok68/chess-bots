#!/usr/bin/env python3
"""arena.py — матч двух .bpy-ботов из начальной позиции.

Оба бота почти детерминированные, поэтому каждая партия начинается
со случайного префикса 0..4 полуходов — иначе все партии были бы клонами.

Запуск:
  python3 bpy/tests/arena.py medium test2_medium --games 200
"""

import argparse
import importlib.util
import json
import multiprocessing as mp
import random
import time
from importlib.machinery import SourceFileLoader
from pathlib import Path

import chess

ROOT = Path(__file__).resolve().parents[2]
BOTS = ROOT / "bpy"
VALUES = {1: 100, 2: 320, 3: 330, 4: 500, 5: 900, 6: 0}


def load(key):
    p = BOTS / f"{key}.bpy"
    spec = importlib.util.spec_from_file_location(
        "arena_" + key.replace("-", "_"), str(p),
        loader=SourceFileLoader("arena_" + key, str(p)))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def material(board):
    s = 0
    for _, p in board.piece_map().items():
        v = VALUES[p.piece_type]
        s += v if p.color else -v
    return s


_MODS = {}


def get_mod(key):
    if key not in _MODS:
        _MODS[key] = load(key)
    return _MODS[key]


def play_game(white, black, max_plies, open_plies, rng):
    board = chess.Board()
    for _ in range(rng.randint(0, open_plies)):
        if board.is_game_over():
            break
        board.push(rng.choice(list(board.legal_moves)))

    for _ in range(max_plies):
        if board.is_game_over():
            break
        bot = white if board.turn == chess.WHITE else black
        mv = bot.pick_move(board.fen())
        try:
            move = chess.Move.from_uci(str(mv))
        except ValueError:
            return -1, "bad uci"
        if move not in board.legal_moves:
            return -1, "illegal"
        board.push(move)

    if board.is_game_over():
        return board.result(), "board"

    diff = material(board)
    if abs(diff) < 50:
        return "1/2-1/2", "material<=0.5"
    return ("1-0" if diff > 0 else "0-1"), f"material {diff:+d}"


def play_task(task):
    i, wk, bk, max_plies, open_plies, seed = task
    rng = random.Random(seed)
    a, b = get_mod(wk), get_mod(bk)
    white, black = (a, b) if i % 2 else (b, a)
    wkey = wk if i % 2 else bk
    result, why = play_game(white, black, max_plies, open_plies, rng)
    return i, wkey, result, why


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("white_key")
    ap.add_argument("black_key")
    ap.add_argument("--games", type=int, default=200)
    ap.add_argument("--max-plies", type=int, default=120)
    ap.add_argument("--open-plies", type=int, default=4)
    ap.add_argument("--seed", type=int, default=None)
    ap.add_argument("--workers", type=int, default=max(1, mp.cpu_count() - 1))
    ap.add_argument("--out", default=str(Path(__file__).resolve().parent / "arena_result.json"))
    args = ap.parse_args()


    a, b = load(args.white_key), load(args.black_key)
    print(f"матч: {args.white_key} vs {args.black_key} | партий: {args.games} "
          f"| max plies: {args.max_plies}")
    print("-" * 64)

    score_a = score_b = 0.0
    seed0 = args.seed if args.seed is not None else random.randrange(1 << 30)
    tasks = [(i, args.white_key, args.black_key, args.max_plies, args.open_plies,
              seed0 + i) for i in range(1, args.games + 1)]
    res = {"a": args.white_key, "b": args.black_key, "a_wins": 0, "b_wins": 0,
           "draws": 0, "errors": 0, "games": args.games, "details": []}
    t0 = time.time()

    done = 0
    with mp.Pool(args.workers) as pool:
        for i, wkey, result, why in pool.imap_unordered(play_task, tasks, chunksize=1):
            done += 1
            if result == -1:
                res["errors"] += 1
                res["details"].append({"game": i, "white": wkey, "result": "error", "why": why})
            else:
                if result == "1-0":
                    winner = wkey
                elif result == "0-1":
                    winner = args.black_key if wkey == args.white_key else args.white_key
                else:
                    winner = "draw"

                if winner == args.white_key: score_a += 1
                elif winner == args.black_key: score_b += 1
                else: score_a += 0.5; score_b += 0.5

                if winner == args.white_key: res["a_wins"] += 1
                elif winner == args.black_key: res["b_wins"] += 1
                else: res["draws"] += 1
                res["details"].append({"game": i, "white": wkey, "result": result, "why": why})

            if done % 20 == 0 or done == args.games:
                el = time.time() - t0
                print(f"  {done:3d}/{args.games}  {args.white_key} {score_a:5.1f} : "
                      f"{score_b:5.1f} {args.black_key}  ({el:5.0f}s)", flush=True)

    res["details"].sort(key=lambda d: d["game"])

    res["score_a"] = score_a
    res["score_b"] = score_b
    Path(args.out).write_text(json.dumps(res, ensure_ascii=False, indent=2), encoding="utf-8")
    print("-" * 64)
    print(f"ИТОГ: {args.white_key} {score_a} : {score_b} {args.black_key} "
          f"(побед {res['a_wins']} / {res['b_wins']}, ничьих {res['draws']}, ошибок {res['errors']})")
    print(f"отчёт: {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
