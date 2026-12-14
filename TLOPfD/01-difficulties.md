# Уровни сложности

Порядок от самого слабого к самому сильному. Всё, что с 1-го по 8-й —
уже существует; с 9-го по 13-й — план.

| № | Уровень | Статус | Где лежит |
|---|---|---|---|
| 1 | Extra Easy | есть | `bpy/extra-easy.bpy` (питон, LIMIT 31) |
| 2 | Easy | есть | `bpy/easy.bpy` (питон, LIMIT 62) |
| 3 | Medium | есть | `bpy/medium.bpy` (питон, 1 ply); резерв — `bpy/reserve_medium.bpy` |
| 4 | Extra Medium | есть | `bpy/extra-medium.bpy` (питон, 2 ply, LIMIT 256) |
| 5 | Not Hard | есть | `bpy/not-hard.bpy` (питон, 3 ply, branch 3) |
| 6 | Hard | есть | `bpy/hard.bpy` (питон, 5 ply, branch 4) |
| 7 | Extra Hard | есть | `bpy/bb/extra-hard.bb` (C++, UCI; исходники `c/extra-hard/`) |
| 8 | Not Impossible | есть | `bpy/bb/not-impossible.bb` (C++, UCI; исходники `c/not-impossible/`) |
| 9 | Impossible | **план** | будет на C/C++ |
| 10 | Extra Impossible | **план** | будет на C/C++ |
| 11 | Slay | **план** | будет на C/C++ |
| 12 | Slay Bitch | **план** | будет на C/C++ |
| 13 | Rich Slay Bitch | **план** | будет на C/C++ |

## Примечания

- Уровни 1–6 — Python-боты, один файл `bpy/<ключ>.bpy`, контракт
  `pick_move(fen) -> uci`, метаданные `NAME` и `LEVEL`.
- Начиная с 7-го уровня — отдельные движки: бинарник в `bpy/bb/*.bb`,
  исходники в `c/<имя>/`. Реестр `bpy/bb/bb.json` хранит `name`, `level`,
  `kind`, `sha256` и статус загрузки.
- `not-impossible.bb` — 8-й уровень, концепт «Lite Impossible» (как Not Hard
  к Hard): та же философия рисков, что у Extra Hard, но оценка сильнее
  (PST-таблицы, strategy-компонент) и лимиты выше. Сознательно не
  непобедимый — выше оставлены уровни 9–13.
- «Выше Extra Hard — на C/C++»: под это отведена папка `c/`. Там уже лежат
  `chess.hpp` (Disservin, header-only) и рабочие `Makefile`.
- Плановые 9–13 пока не имеют ни кода, ни имени файла — их надо будет
  завести по той же схеме: `c/<имя>/` + `.bb` в `bpy/bb/`.
