# chess-bots

Веб-шахматы с ботами: Flask-сервер + браузерный фронтенд, Python-боты разных
уровней сложности, бинарные боты (`.bb`, включая Stockfish) и C++-боты на
header-only библиотеке [Disservin/chess-library](https://github.com/Disservin/chess-library).

## Структура

```
app.py                  Flask-сервер: раздача html/, REST API, загрузка ботов
html/                   Фронтенд (игра, список ботов, комментарии)
bpy/                    Python-боты (*.bpy) + тестовая инфраструктура
bpy/bb/                 Бинарные боты (.bb) и реестр bb.json
bpy/bcpy/               Комментаторы (actions.json, sarcasm.json)
bpy/tests/              arena.py, server_match.py, testn_probe.py, отчёты
c/                      Исходники C++-ботов (not-hard, not-impossible, test_not-hard)
TLOPfD/                 Дорожная карта уровней сложности
```

## Уровни сложности

Полная таблица — в [`TLOPfD/01-difficulties.md`](TLOPfD/01-difficulties.md).
Лестница из 13 уровней от `extra-easy` до `rich-slay-bitch`; уровни 1–8
существуют, 9–13 в планах. Кратко:

| Уровень | Бот | Реализация |
|---|---|---|
| Extra Easy | `bpy/extra-easy.bpy` | Python, LIMIT 31 |
| Easy | `bpy/easy.bpy` | Python, LIMIT 62 |
| Medium | `bpy/medium.bpy` | Python, 1 ply |
| Extra Medium | `bpy/extra-medium.bpy` | Python, 2 ply |
| Not Hard | `bpy/not-hard.bpy` | Python, 3 ply |
| Hard | `bpy/hard.bpy` | Python, 5 ply |
| Extra Hard | `bpy/extra-hard.bpy` | Python, 7 ply |
| Not Impossible | `bpy/bb/not-impossible.bb` | C++, исходники в `c/not-impossible/` |
| Hard (top) | `bpy/bb/stockfish.bb` | UCI-бот, movetime 500 мс |

## Формат ботов

**Python-бот** — один файл `bpy/<ключ>.bpy`:

```python
NAME = "Medium"          # отображаемое имя
LEVEL = "medium"         # уровень сложности

def pick_move(fen: str) -> str:
    ...
    return "e2e4"        # ход в UCI
```

**Бинарный бот** — исполняемый файл `bpy/bb/<имя>.bb`, зарегистрированный в
`bpy/bb/bb.json` (имя, уровень, тип `executable` или `uci`, movetime, sha256).
Сервер при загрузке прогоняет тестовый прогон (`BB_TEST_TIMEOUT`) и помечает
статус в реестре.

**C++-бот** — папка в `c/<имя>/` с `main.cpp` и `chess.hpp`. Сборка:

```bash
cd c/not-hard
make            # release-сборка по умолчанию (g++, -O3, LTO)
make debug      # с ASan/UBSan
make release    # переносимая, без -march=native
```

## Запуск сервера

```bash
pip install flask chess
python3 app.py
```

Сервер отдаёт фронтенд из `html/` и API: `POST /api/game`, `GET /api/game/<id>`
(каждый GET двигает партию на полуход), movetime по умолчанию 5000 мс.

## Тесты

```bash
python3 bpy/tests/testn_probe.py                  # дымовой прогон всех ботов
python3 bpy/tests/arena.py medium hard --games 200 --workers 6
python3 bpy/tests/server_match.py medium hard --games 8
```

Подробности и результаты матчей — [`bpy/tests/README.md`](bpy/tests/README.md).

## Credits

- [chess-library (chess.hpp)](https://github.com/Disservin/chess-library) —
  header-only шахматная логика для C++-ботов, © 2023 disservin, MIT License
  (v0.9.10, файл автогенерируемый — не редактировать руками).
- [Stockfish](https://stockfishchess.org/) — движок, распространяемый как
  `bpy/bb/stockfish.bb` (уровень hard). Stockfish — GPL-3.0: бинарник
  распространяется на условиях GPL-3.0 независимо от лицензии этого репозитория.
- [python-chess](https://github.com/niklasf/python-chess) — шахматная логика
  на стороне сервера.
- [Flask](https://flask.palletsprojects.com/) — веб-сервер и API.

## License

Код этого репозитория — MIT (см. [LICENSE](LICENSE)). Сторонние компоненты —
под своими лицензиями (см. Credits).
