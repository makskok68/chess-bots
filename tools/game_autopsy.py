#!/usr/bin/env python3
"""Вскрытие партии: See против кого-либо.

Принципы (по ТЗ makskok68):
- Скрипт не умеет говорить «всё работает как надо». Он ищет плохие места.
- Stockfish — свидетель, не судья: его вердикты — улики, а не истина.
  Ход See, отклонившийся от совета SF, — «авторская развилка», а не ошибка,
  пока объективная цена (по оценке до/после) не говорит обратное.
- Серьёзные проблемы, которые обычно игнорируют, проверяются отдельно
  (самообман шкалы, пустой пул, дежавю кеша, деградация досье).

Запуск:
  python3 tools/game_autopsy.py games/<id>.json
"""
import json
import os
import subprocess
import sys

import chess

SF = os.environ.get("SF_PATH",
                    "/tmp/sf19/stockfish/stockfish-linux-x86-64-universal")
SEE = os.environ.get("SEE_PATH",
                     os.path.join(os.path.dirname(__file__), "..", "c", "see", "see"))

SEE_MS = 5000
SF_MS = 250
SF_DEEP_MS = 2000

BLUNDER = 300    # потеря cp, с которой ход становится зевком
MISTAKE = 120
INACCURACY = 50
SELF_DECEPTION = 150


class Eng:
    def __init__(self, path, name, dbg=None):
        env = dict(os.environ, SEE_DBG="1") if dbg else None
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL,
                                  text=True, bufsize=1, env=env)
        self.name = name
        self._send("uci")
        while True:
            line = self.p.stdout.readline()
            if not line or line.strip() == "uciok":
                break
        self._send("ucinewgame")
        self._send("isready")
        while self.p.stdout.readline().strip() != "readyok":
            pass

    def _send(self, s):
        self.p.stdin.write(s + "\n")
        self.p.stdin.flush()

    def ask(self, moves, movetime):
        self._send(f"position startpos moves {' '.join(moves)}")
        self._send(f"go movetime {movetime}")
        cp, src, pool, psych = None, None, False, None
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError(f"{self.name} умер")
            if "score cp" in line and cp is None:
                cp = int(line.split("score cp ")[1].split()[0])
            if "score mate" in line and cp is None:
                m = int(line.split("score mate ")[1].split()[0])
                cp = 100000 if m > 0 else -100000
            if line.startswith("info string psych:"):
                psych = line.strip()
            if line.startswith("dbg line"):
                pool = True
            if line.startswith("dbg pick"):
                src = line.split("src ")[1].split()[0] if " src " in line else "?"
            if line.startswith("bestmove"):
                return line.split()[1], cp, src, pool, psych

    def quit(self):
        try:
            self._send("quit")
            self.p.wait(timeout=2)
        except Exception:
            self.p.kill()


def load_game(path):
    if path.endswith(".json"):
        sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parent.parent))
        from server.jsonio import read_json
        g = read_json(path)
        return g["history_san"], g
    raise SystemExit("пока поддержан только JSON из games/")


def main():
    if sys.argv[1] == "--report":
        verdicts = json.load(open(sys.argv[2]))
        meta = {"id": "из кеша вердиктов"}
        report(verdicts, meta)
        return
    history, meta = load_game(sys.argv[1])
    n = len(history)
    boards = []
    b = chess.Board()
    for san in history:
        boards.append(b.copy())
        b.push_san(san)
    boards.append(b.copy())

    sf = Eng(SF, "SF")
    see = Eng(SEE, "SEE", dbg="1")

    verdicts = []
    for i in range(n):
        board = boards[i]
        side = "white" if board.turn == chess.WHITE else "black"
        uci_hist = [m.uci() for m in board.move_stack]
        sf_mv, sf_cp, _, _, _ = sf.ask(uci_hist, SF_MS)
        played = board.parse_san(history[i]).uci()
        see_mv = see_cp = see_src = None
        pool = None
        psych = None
        if side == "black" and meta.get("black", {}).get("bot") == "see":
            see_mv, see_cp, see_src, pool, psych = see.ask(uci_hist, SEE_MS)
        verdicts.append({
            "ply": i + 1, "side": side, "san": history[i], "played": played,
            "sf_best": sf_mv, "sf_cp": sf_cp,
            "see_mv": see_mv, "see_cp": see_cp, "see_src": see_src,
            "pool": pool, "psych": psych,
        })
        print(f"[{i+1:3d}/{n}] {side:5s} {history[i]:7s} sf={sf_mv} cp={sf_cp}"
              + (f" see={see_mv}({see_src})" if see_mv else ""), flush=True)
    sf.quit()
    see.quit()
    json.dump(verdicts, open(f"/tmp/{meta.get('id','game')}_verdicts.json", "w"))
    report(verdicts, meta)


def white_cp(cp, white_to_move):
    return cp if white_to_move else -cp


def report(v, meta):
    n = len(v)
    wcp = []
    for r in v:
        white_turn = r["side"] == "white"
        wcp.append(white_cp(r["sf_cp"], white_turn) if r["sf_cp"] is not None else 0)

    print("\n" + "=" * 62)
    print("ВСКРЫТИЕ", meta.get("id", "?"), "|", meta.get("result", "?"))
    print("=" * 62)

    # 1) Цена ходов: эффект хода i — это wcp[i+1] - wcp[i]; знак приводим
    # к глазам сделавшего ход (плюс = потерял cp, минус = приобрёл).
    # Мат по краям: после последнего хода позиции нет — берём ±100000.
    print("\n== Цена ходов (по SF, глазами сделавшего ход) ==")
    problems = []
    for i in range(n):
        r = v[i]
        after = wcp[i + 1] if i + 1 < n else (100000 if r["side"] == "white" else -100000)
        loss = (wcp[i] - after) if r["side"] == "white" else (after - wcp[i])
        r["loss"] = loss
        r["gain"] = -loss
        tag = None
        if loss >= BLUNDER:
            tag = "ЗЕВАК"
        elif loss >= MISTAKE:
            tag = "ошибка"
        elif loss >= INACCURACY:
            tag = "неточность"
        elif loss <= -MISTAKE:
            tag = "приз"
        if tag:
            problems.append((i, r, tag, loss))
    for i, r, tag, loss in problems:
        who = "человек" if r["side"] == "white" else "See"
        print(f"  ply {i+1:3d} [{who}] {r['san']:7s} {tag:10s} {loss:+6d} | SF звал {r['sf_best']}")

    # 2) Авторские развилки See: отклонился от SF, но объективно дёшево.
    print("\n== Авторские развилки See (SF звал другое, цена приемлемая) ==")
    forks = 0
    for i, r in enumerate(v):
        if r["side"] != "black" or r["see_mv"] is None:
            continue
        if r["see_mv"] != r["sf_best"] and r["loss"] < MISTAKE:
            forks += 1
            print(f"  ply {i+1:3d} See {r['see_mv']} vs SF {r['sf_best']} "
                  f"(цена {r['loss']:+d}, src {r['see_src']})")
    if forks == 0:
        print("  (не встретились — либо See шёл за SF, либо платил за свое)")

    # 3) Потенциально плохие ходы See: высокая объективная цена.
    print("\n== Потенциально плохие места See (цена > порога) ==")
    bad = []
    for i, r in enumerate(v):
        if r["side"] != "black" or r["see_mv"] is None:
            continue
        if r["loss"] >= MISTAKE:
            bad.append((i, r))
    if not bad:
        print("  (таких не нашлось, но проверка была — это не «всё работает»)")
    for i, r in bad:
        forced = " ВЫНУЖДЕНО (SF звал то же)" if r["see_mv"] == r["sf_best"] else ""
        print(f"  ply {i+1:3d} See {r['see_mv']} цена {r['loss']:+d} "
              f"(src {r['see_src']}, SF звал {r['sf_best']}){forced}")

    # 4) Авторство и Multi.
    print("\n== Авторство ходов See ==")
    srcs = {}
    breath = 0
    for r in v:
        if r["see_src"] is None:
            continue
        srcs[r["see_src"]] = srcs.get(r["see_src"], 0) + 1
        if r["see_src"] == "Multi" and not r["pool"]:
            breath += 1
    total_see = sum(srcs.values()) or 1
    for k, c in sorted(srcs.items(), key=lambda x: -x[1]):
        print(f"  {k:8s} {c:3d} ({100 * c // total_see}%)")
    if breath:
        print(f"  !! последний вдох сработал {breath} раз — пул опустел")

    # 5) Досье психопата: деградация и готовность.
    print("\n== Досье психопата ==")
    psychs = [r["psych"] for r in v if r["psych"]]
    if psychs:
        print("  первый:", psychs[0][:90])
        print("  последний:", psychs[-1][:90])
    else:
        print("  (нечего показать — партия без SEE_DBG?)")

    # 6) Самообман шкалы: See доволен там, где objectively худо.
    print("\n== Самообман шкалы (see_cp оптимистичнее sf_cp) ==")
    lies = 0
    for i, r in enumerate(v):
        if r["see_cp"] is None or r["sf_cp"] is None:
            continue
        if r["see_cp"] > SELF_DECEPTION and r["sf_cp"] < -300:
            lies += 1
            print(f"  ply {i+1:3d}: See верит в {r['see_cp']:+d}, SF говорит {r['sf_cp']:+d}")
    if lies == 0:
        print("  (расхождений сверх порога нет)")

    # 7) Дежавю: см. также детеминизм — одинаковые ходы подряд от кеша.
    print("\n== Дежавю кеша (одинаковый ход на соседних ходах See) ==")
    prev_mv = None
    dejavu = 0
    for r in v:
        if r["see_mv"] is None:
            continue
        if r["see_mv"] == prev_mv:
            dejavu += 1
            print(f"  ply {r['ply']}: снова {r['see_mv']} (src {r['see_src']})")
        prev_mv = r["see_mv"]
    if dejavu == 0:
        print("  (не встретилось)")

    print("\n== Итог ==")
    print("  (напоминание ТЗ: SF — свидетель, не судья; развилки See — его мнения)")
    human_bad = sum(1 for _, r, _, _ in problems if r["side"] == "white")
    see_bad_all = sum(1 for _, r, _, _ in problems if r["side"] == "black")
    print(f"  ходов: {n}, проблемных ходов: {len(problems)} "
          f"(человек {human_bad}, See {see_bad_all}), "
          f"развилок See: {forks}, плохих мест See: {len(bad)}")


if __name__ == "__main__":
    main()
