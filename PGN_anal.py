
#!/usr/bin/env python3

import chess
import chess.pgn
import chess.engine
import io
import sys
from pathlib import Path

# Stockfish 19 из проекта ~/chess
ENGINE_PATH = Path(__file__).resolve().parent / "bpy/bb/stockfish.bb"

DEPTH = 18
TIME_LIMIT = 0.15

PGN = r"""
[Event "Vs. Computer"]
[Site "Chess.com"]
[Date "2026-12-17"]
[White "Миттенс"]
[Black "MaksKok45"]
[Result "0-1"]
[WhiteElo "1200"]
[BlackElo "800"]
[TimeControl "-"]
[Termination "MaksKok45 won by checkmate"]

1. e3 b6 2. g3 Bb7 3. d4 $4 Nf6 $9 4. f3 $6 Ng8 $6
5. e4 e6 6. Nh3 f5 $2 7. Qd2 $2 Nf6 8. Kf2 $2 fxe4 $1
9. Qe2 $6 d5 $9 10. fxe4 $6 dxe4 11. Ng5 e5 $9
12. Qc4 $4 Qxd4+ 13. Be3 $2 Ng4+ 14. Kg2 $2 Qxe3 $4
15. Qe6+ $9 Be7 $1 16. Qf7+ $2 Kd7 $9 17. Qe6+ $1 Ke8 $6
18. Bb5+ $1 c6 19. Qf7+ $1 Kd8 20. Rd1+ $1 Nd7
21. h4 $4 Qf2+ $3 22. Qxf2 Nxf2 23. Nf7+ Kc7
24. Kxf2 cxb5 25. Rxd7+ $2 Kxd7 26. Nxh8 Rxh8
27. Ke3 Bc5+ 28. Ke2 e3 29. Nc3 $2 b4 30. Na4 Ba6+
31. Ke1 Bd4 32. c3 bxc3 33. bxc3 Bxc3+ 34. Nxc3 Bc4
35. a3 Rf8 36. Rd1+ Kc6 37. Ne2 Rf2 38. Rd8 Rxe2+
39. Kd1 b5 40. Ra8 Kb6 41. Rd8 Ra2 42. Rd6+ Kc5
43. Rd8 a5 44. Rc8+ Kd4 45. Re8 $6 b4 $9
46. axb4 axb4 $9 47. Rc8 e2+ 48. Ke1 Ke3
49. Ra8 Rb2 $9 50. Ra1 Bb3 51. g4 Ra2
52. Rxa2 Bxa2 53. g5 b3 54. h5 b2 55. h6 b1=R# 0-1
"""


def score_value(score, pov):
    """Преобразует оценку движка в числовое значение."""
    s = score.pov(pov)

    if s.is_mate():
        mate = s.mate()
        if mate is None:
            return 0
        return 100000 if mate > 0 else -100000

    return s.score() or 0


def format_score(score, pov):
    s = score.pov(pov)

    if s.is_mate():
        mate = s.mate()
        if mate is None:
            return "мат"
        return f"мат через {abs(mate)} ход."

    return f"{s.score() / 100:+.2f}"


def classify(loss):
    if loss < 20:
        return "Хороший ход"
    if loss < 50:
        return "Неточность"
    if loss < 100:
        return "Ошибка"
    return "Зевок"


def pv_to_san(board, pv, limit=7):
    """Переводит вариант движка в шахматную нотацию."""
    temp = board.copy()
    result = []

    for move in pv[:limit]:
        if move not in temp.legal_moves:
            break

        result.append(temp.san(move))
        temp.push(move)

    return " ".join(result)


def analyze_game():
    game = chess.pgn.read_game(io.StringIO(PGN))

    if game is None:
        sys.exit("Не удалось прочитать PGN.")

    if not ENGINE_PATH.is_file():
        sys.exit(f"Stockfish не найден: {ENGINE_PATH}")

    print("=" * 60)
    print("АНАЛИЗ ПАРТИИ")
    print(f'{game.headers["White"]} — {game.headers["Black"]}')
    print(f'Результат: {game.headers["Result"]}')
    print("=" * 60)

    try:
        engine = chess.engine.SimpleEngine.popen_uci(str(ENGINE_PATH))
    except Exception as exc:
        sys.exit(f"Не удалось запустить Stockfish: {exc}")

    board = game.board()
    limit = chess.engine.Limit(depth=DEPTH, time=TIME_LIMIT)

    mistakes = 0

    try:
        for ply, move in enumerate(game.mainline_moves()):
            if move not in board.legal_moves:
                print(f"Некорректный ход на полуходе {ply + 1}")
                break

            mover = board.turn
            color = "Белые" if mover else "Чёрные"
            number = board.fullmove_number
            notation = board.san(move)

            # Позиция до хода
            before_board = board.copy()

            info_before = engine.analyse(board, limit)
            best_move = info_before.get("pv", [None])[0]

            if best_move is None:
                break

            before_score = score_value(info_before["score"], mover)

            # Реальный ход партии
            board.push(move)

            # Оценка результата реального хода
            info_after = engine.analyse(board, limit)
            after_score = score_value(info_after["score"], mover)

            loss = max(0, before_score - after_score)

            # Выводим только ходы, которые заметно ухудшили позицию
            if loss >= 20:
                mistakes += 1

                print()
                print("-" * 60)
                print(f"{number}{'.' if mover else '...'} {notation}")
                print(f"{color}: {classify(loss)}")
                print(f"Потеря оценки: {loss / 100:.2f}")
                print(
                    f"Оценка до хода: "
                    f"{format_score(info_before['score'], mover)}"
                )
                print(
                    f"Оценка после хода: "
                    f"{format_score(info_after['score'], mover)}"
                )

                print(
                    "Лучше было:",
                    before_board.san(best_move)
                )

                pv = info_before.get("pv", [])
                if pv:
                    print("Вариант Stockfish:", pv_to_san(before_board, pv))

                if before_board.is_check():
                    print("Причина для проверки: король был под шахом.")

                if before_board.is_capture(move):
                    print("Примечание: выбран ход со взятием.")

                if board.is_check():
                    print("После хода сопернику объявлен шах.")

                if board.is_checkmate():
                    print("Мат!")

        print()
        print("=" * 60)
        print(f"Анализ завершён. Найдено ошибок/неточностей: {mistakes}")
        print("=" * 60)

    finally:
        engine.quit()


if __name__ == "__main__":
    analyze_game()

