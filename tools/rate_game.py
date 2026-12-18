#!/usr/bin/env python3
"""Навесить Chess.com-подобные метки на готовую партию (games/<id>.json).

Запуск: python3 tools/rate_game.py games/<id>.json
Рыба: env SF_BIN=... либо bpy/bb/stockfish.bb из реестра.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from server.jsonio import read_json, write_json  # noqa: E402
from server.move_rater import rate_game  # noqa: E402


def main():
    path = Path(sys.argv[1])
    record = read_json(path)
    hist = record.get("history_san") or []
    print(f"анализирую {path.name}: {len(hist)} ply...", flush=True)
    from server.move_rater import compact_tags
    tags = rate_game(hist)
    anal = {"id": record["id"], "ply": len(hist),
            "history_tags": compact_tags(tags)}
    anal_path = path.parent / "anal" / f"{record['id']}.json"
    anal_path.parent.mkdir(parents=True, exist_ok=True)
    write_json(anal_path, anal)
    print(f"теги: {anal_path}")
    if "history_tags" in record:
        del record["history_tags"]
        write_json(path, record)
    from collections import Counter
    counts = Counter(t["tag"] for t in tags)
    print("итог:", dict(counts))
    for i, (san, t) in enumerate(zip(hist, tags), 1):
        who = "See" if i % 2 == 0 else "чел"
        if t["tag"] not in ("excellent", "forced"):
            print(f"  {i:3d} [{who}] {t['san']}{t['glyph']:2s} "
                  f"({t['tag']}, {t['drop_wp']:+.1f}%)")


if __name__ == "__main__":
    main()
