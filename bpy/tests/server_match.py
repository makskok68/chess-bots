#!/usr/bin/env python3
"""server_match.py — матч ботов через живой сервер (HTTP API), не через импорт.

Использует /api/game: создаёт партию бот-против-бота, опрашивает
/api/game/<id> (каждый GET двигает партию на один полуход), пока не закончится.

  python3 bpy/tests/server_match.py medium test4_medium --games 24
"""

import argparse
import json
import time
import urllib.request
from pathlib import Path

BASE = "http://127.0.0.1:5001"
VALUES = {1: 100, 2: 320, 3: 330, 4: 500, 5: 900, 6: 0}


def post(path, data):
    req = urllib.request.Request(
        BASE + path, data=json.dumps(data).encode(),
        headers={"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=30))


def get(path):
    return json.load(urllib.request.urlopen(BASE + path, timeout=30))


def material(fen):
    import chess
    b = chess.Board(fen)
    s = 0
    for _, p in b.piece_map().items():
        v = VALUES[p.piece_type]
        s += v if p.color else -v
    return s


def play(a, b, max_plies):
    g = post("/api/game", {
        "white": {"type": "bot", "bot": a},
        "black": {"type": "bot", "bot": b},
        "bot_delay": 0, "commentator": "none"})
    gid = g["id"]
    while g["status"] == "playing" and len(g["history"]) < max_plies:
        g = get("/api/game/" + gid)

    if g["status"] != "playing":
        return g["result"], "board", len(g["history"]), g["notices"]
    diff = material(g["fen"])
    res = "1-0" if diff > 50 else ("0-1" if diff < -50 else "1/2-1/2")
    return res, f"material {diff:+d}", len(g["history"]), g["notices"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--games", type=int, default=24)
    ap.add_argument("--max-plies", type=int, default=90)
    args = ap.parse_args()

    bots = {x["key"] for x in get("/api/bots")}
    for k in (args.a, args.b):
        if k not in bots:
            print(f"нет бота {k} в сервере; есть: {sorted(bots)}")
            return 1

    sa = sb = 0.0
    t0 = time.time()
    print(f"серверный матч: {args.a} vs {args.b}, партий {args.games}")
    for i in range(1, args.games + 1):
        white, black = (args.a, args.b) if i % 2 else (args.b, args.a)
        res, why, plies, notices = play(white, black, args.max_plies)
        if res == "1-0":
            win = white
        elif res == "0-1":
            win = black
        else:
            win = "draw"
        if win == args.a: sa += 1
        elif win == args.b: sb += 1
        else: sa += 0.5; sb += 0.5
        note = (" | " + "; ".join(notices)) if notices else ""
        print(f"  {i:2d}. {white[:9]:9s}(б) - {black[:9]:9s}(ч)  {res:7s} "
              f"{plies:3d} пх  {why}{note}", flush=True)

    print("-" * 60)
    print(f"ИТОГ через сервер: {args.a} {sa} : {sb} {args.b}  "
          f"({time.time() - t0:.0f}s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
