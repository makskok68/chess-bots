import logging
import re

from flask import Flask

from server.bots import load_bots, load_commentators
from server.routes import register_routes


class _NoPollSpam(logging.Filter):
    """Поллинги списка партий и фетчи комментариев забивают access-лог:
    игру в терминале видно по строкам [game ...], а не по GET-простыне."""

    _NOISE = re.compile(r'"GET /api/games |"GET /api/game/[0-9a-f]+/comment ')

    def filter(self, record):
        return self._NOISE.search(record.getMessage()) is None


logging.getLogger("werkzeug").addFilter(_NoPollSpam())

app = Flask(__name__, static_folder=None)

register_routes(app)

if __name__ == "__main__":
    load_bots()
    load_commentators()
    app.run(host="0.0.0.0", port=5001, debug=True, use_reloader=False, threaded=True)
