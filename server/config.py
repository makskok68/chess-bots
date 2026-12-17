import re
from pathlib import Path

import chess

BASE = Path(__file__).resolve().parent.parent
HTML_DIR = BASE / "html"
BOTS_DIR = BASE / "bpy"
BB_DIR = BOTS_DIR / "bb"
BB_REGISTRY = BB_DIR / "bb.json"
COMMENTATORS_DIR = BOTS_DIR / "bcpy"
GAMES_DIR = BASE / "games"
GAMES_DIR.mkdir(exist_ok=True)

BOT_MAX_ATTEMPTS = 3
BB_TEST_TIMEOUT = 150
DEFAULT_MOVETIME = 5000
RATER_MOVETIME_MS = 400  # рыбья часть бюджета 500мс; вторичке хватает 0.2мс, кеш на полпли делает второй вызов даром

# Уровни для UCI-движков, у которых нет записи в bb.json (реестр не в git:
# на свежем клоне файл создаётся с нуля, и уровень надо брать отсюда).
BB_DEFAULT_LEVELS = {
    "extra-hard.bb": "hard",
    "not-impossible.bb": "Impossible",
    "impossible.bb": "Impossible",
    "extra-impossible.bb": "Extra Impossible",
    "bitch-slay.bb": "Bitch Slay",
    "slay.bb": "Slay",
    "see.bb": "¿¿¿",
}
START_FEN = chess.STARTING_FEN
UCI_RE = re.compile(r'^\s*([a-h][1-8][a-h][1-8][qrbnQRBN]?)\s*$')
