# chess-bots

Веб-шахматы с ботами: Flask-сервер + ванильный браузерный фронтенд, Python-боты
низких уровней, C++ UCI-движки на header-only библиотеке
[Disservin/chess-library](https://github.com/Disservin/chess-library) и Stockfish
в роли «топа».

Фирменная черта линейки — **система рисков**: отдельный от eval канал оценки
опасности в сырых единицах (висячие фигуры, шахи, прогулки короля, повторения),
который фильтрует пул кандидатов, участвует в тай-брейке и в формуле выбора
хода. Risk — фундамент, eval — кровля. Отсюда и характеры ботов: жадные,
трусливые, непредсказуемые.

## Структура

```
app.py                  Flask-сервер: раздача html/, REST API, загрузка ботов
html/                   Фронтенд: игра (chess/), список партий (func/)
html/chess/see*.html    Хоррор-режим бота See («Быть увиденным»)
bpy/                    Python-боты (*.bpy)
bpy/bb/                 Бинарные боты (*.bb); реестр bb.json — кэш, вне git
bpy/bcpy/               Комментаторы (dev, queen, rbc, ...)
bpy/tests/              arena.py, server_match.py, testn_probe.py, отчёты
c/                      Исходники C++-движков + рабочие прототипы (not-hard, test_not-hard)
games/                  Записи партий сервера (JSON, вне git)
TLOPfD/                 Дорожная карта уровней и объяснение «как всё устроено»
```

## Уровни сложности

Полная таблица и концепты — в [`TLOPfD/01-difficulties.md`](TLOPfD/01-difficulties.md),
устройство движков — в [`TLOPfD/02-how-everything-works.md`](TLOPfD/02-how-everything-works.md).

| № | Уровень | Где лежит | Реализация |
|---|---|---|---|
| 1 | Extra Easy | `bpy/extra-easy.bpy` | Python, LIMIT 31 |
| 2 | Easy | `bpy/easy.bpy` | Python, LIMIT 62 |
| 3 | Medium | `bpy/medium.bpy` | Python, 1 ply |
| 4 | Extra Medium | `bpy/extra-medium.bpy` | Python, 2 ply |
| 5 | Not Hard | `bpy/not-hard.bpy` | Python, 3 ply |
| 6 | Hard | `bpy/hard.bpy` | Python, 5 ply |
| 7 | Extra Hard | `bpy/bb/extra-hard.bb` | C++ UCI, 7 ply, `c/extra-hard/` |
| 8 | Not Impossible | `bpy/bb/not-impossible.bb` | C++ UCI, 8 ply, rbranch, `c/not-impossible/` |
| 9 | Impossible | `bpy/bb/impossible.bb` | C++ UCI, планёрный поиск из 3 алгоритмов, `c/impossible/` |
| 10 | Extra Impossible | `bpy/bb/extra-impossible.bb` | C++ UCI, планёрка + саб-оценщики этапов, `c/extra-impossible/` |
| 11 | Slay | `bpy/bb/slay.bb` | C++ UCI, охота без eval-страха и рисков, раздвоение (30% — честный EI), `c/slay/` |
| 12 | Bitch Slay | `bpy/bb/bitch-slay.bb` | C++ UCI, MoE-архитектура на генерации веток: 4 эксперта + пул из 5 планов, `c/bitch-slay/` |
| — | Hard (top) | `bpy/bb/stockfish.bb` | [Stockfish](https://stockfishchess.org/), UCI |
| — | ¿¿¿ | `bpy/bb/see.bb` | C++ UCI + хоррор-фронт, `c/see/`, `html/chess/see*` |

Выше Extra Hard всё на C/C++: бинарники в `bpy/bb/*.bb` (не в git — собираются
локально, `-march=native`), исходники в `c/<имя>/` (в git). Из бинарников в git
только `stockfish.bb`.

## Архитектура: система рисков

- **Оценка (eval)** — материал + PST + позиционные бонусы, абсолют («белые-плюс»).
- **Риск** — отдельная скалярная метрика хода в тех же единицах: висячая
  без защиты = полцены фигуры, шах, промоушен, прогулки короля в дебюте,
  анти-шарканье (штраф за ходы, ведущие к виденным позициям).
- **Выбор хода** — `rbranch = eval + strategy − risk`; пул лучших ходов
  фильтруется по `RISK_CAP`, тай-брейк пула — по риску.
- **Паритет глубин** — линия поиска всегда кончается полуходом противника,
  чтобы рисковать «с открытыми глазами».

## Архитектура: планёрный поиск (Impossible / Extra Impossible)

Три независимых алгоритма-«личности»:

1. **PvE — Построитель**: лёгкий, развивает фигуры, строит 6 веток по 4 ply.
2. **PvP — Проверятель**: мощный (PST + риски), доводит лучшие 3 ветки до
   полноценной глубины.
3. **PvB — Brain/Избиратель**: перепроверяет, выбирает и **кеширует план**;
   пока партия идёт по плану — играет плановые ходы мгновенно, при сюрпризе
   противника вся цепочка пересобирается с текущего FEN.

В Extra Impossible у каждого этапа добавлен саб-оценщик — статическая разметка
безопасности позиций ветки (атакующие vs защитники, висяки), дешевле
по-ply аудита.

## Архитектура: Slay (11) — охота без страха

Базовая личность не имеет eval-страха и не вызывает систему рисков вовсе.
Цены фигур знает, но это меню, а не счёт (входят в оценку листа с весом /100).
Рулят охота (цены чужих фигур под ударом + давление на короля), мат-пол
(мат в 4 ply — единственный страх), скучаю-детектор и марш к чужому королю.
4 ply, линия кончается ходом противника. Раздвоение личности: 30% партий
играет честный Extra Impossible (UCI-опция `Personality`).

## Архитектура: Bitch Slay (12) — MoE на генерации веток

«Высоко специализированная шахматная система, использующая принцип
MoE-архитектуры на генерации веток» (авторская формулировка). База
Extra Impossible, монолит разложен на модули-личности (core / pve / pvp /
pvb / paranoid): 4 эксперта + 3 саб-оценщика + роутер. Четвёртый эксперт —
**Параноик**: идёт аудитом по проверенным линиям, слабое место → «приколы»
(альтернативные ходы), прикол обязан чинить узел и не проседать против
оригинала. План — **пул из 5 живых веток** (по 2 заготовки на ответ
противника на узел); несвежие ветки тихо перегенерируются при плановом
ходе, полный коллапс — только если не покрывает ни одна. PvE — как было
(4 ply), PvP — +6 ply (итого 10) и eval весит ×1.5. Матч против
Extra Impossible: **16:4** (20 партий, movetime 200 мс, без ошибок).

## Формат ботов

**Python-бот** — один файл `bpy/<ключ>.bpy`:

```python
NAME = "Medium"          # отображаемое имя
LEVEL = "medium"         # уровень сложности

def pick_move(fen: str) -> str:
    ...
    return "e2e4"        # ход в UCI
```

**Бинарный бот (UCI-движок)** — исполняемый файл `bpy/bb/<имя>.bb`,
зарегистрированный в `bpy/bb/bb.json`. Уровень берётся по приоритету:
запись в `bb.json` → ответ `id level` в UCI-handshake → `BB_DEFAULT_LEVELS`
в `app.py`. `id level` у C++-движков — по линейке, строчными:
`hard` / `impossible` (Impossible, Not Impossible, Extra Impossible) /
`slay` (Slay, Bitch Slay); See — `¿¿¿`.

**C++-движок** — папка в `c/<имя>/` с `main.cpp` (или набором модулей — у планёрных
уровней это `core.cpp` + личности `pve/pvp/pvb` [+ `slay.cpp`], см. `core.hpp`) и
`chess.hpp`. Сборка одного движка:

```bash
cd c/impossible
make            # сборка + установка в bpy/bb/ (g++, -O3, LTO, -march=native)
make release    # переносимая сборка без -march=native (для чужих машин)
make debug      # с ASan/UBSan
make clean
```

Или диспетчером из `c/`:

```bash
cd c
make bitch-slay         # собрать и установить один (алиас: make slay-bitch)
make CXX=clang++ all    # собрать и установить все; CXX пробрасывается во вложенные сборки
make clean              # почистить все
make help               # список движков
```

В песочнице/на CI движки чисто собираются дефолтным g++ с `-Wall -Wextra
-Wpedantic` без ворнингов; код использует только стандартную библиотеку.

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
  header-only шахматная логика для C++-движков, © 2023 disservin, MIT License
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
