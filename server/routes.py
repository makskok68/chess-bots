import json
import time

import chess
from flask import Response, jsonify, request, send_from_directory, stream_with_context

from server.bots import (bot_list, commentator_list, latest_commentator_key,
                         load_bots, load_commentators, _commentators)
from server.config import GAMES_DIR, HTML_DIR
from server.games import (_game_from_record, _games, _load_game_record,
                          _new_game_id, advance, apply_move, current_side,
                          game_summary, load_anal, parse_side, save_game,
                          state)
import gzip

def register_routes(app):
    # ---------- статика ----------

    @app.route("/")
    def index():
        return send_from_directory(HTML_DIR, "index.html")


    @app.route("/<path:name>")
    def static_files(name):
        return send_from_directory(HTML_DIR, name)


    # ---------- API ----------

    @app.get("/api/bots")
    def api_bots():
        load_bots()
        return jsonify(bot_list())


    @app.get("/api/bots/commentators/")
    def api_commentators():
        load_commentators()
        return jsonify(commentator_list())


    @app.post("/api/game")
    def api_new_game():
        data = request.get_json(force=True, silent=True) or {}
        try:
            white = parse_side(data.get("white", {"type": "human"}))
            black = parse_side(data.get("black", {"type": "human"}))
        except ValueError as e:
            return jsonify({"error": str(e)}), 400

        try:
            delay = float(data.get("bot_delay", 1.0))
        except (TypeError, ValueError):
            delay = 1.0
        delay = max(0.0, min(10.0, delay))

        csel = data.get("commentator", "latest")
        if csel == "none":
            commentator_key = None
        elif not csel or csel == "latest":
            commentator_key = latest_commentator_key()
        elif csel in _commentators:
            commentator_key = csel
        else:
            commentator_key = latest_commentator_key()

        g = {
            "id": _new_game_id(),
            "board": chess.Board(),
            "white": white,
            "black": black,
            "history_san": [],
            "status": "playing",
            "result": None,
            "notices": [],
            "bot_delay": delay,
            "last_move_at": time.time(),
            "commentator_key": commentator_key,
            "last_comment": None,
            "last_comment_seq": 0,
            "move_seq": 0,
            "comments": [],
        }
        _games[g["id"]] = g
        save_game(g)
        advance(g)
        return jsonify(state(g))


    @app.get("/api/games")
    def api_games():
        games = {}

        for path in sorted(GAMES_DIR.glob("*.json")):
            try:
                data = path.read_bytes()

                if data[:2] == b"\x1f\x8b":
                   data = gzip.decompress(data)

                record = json.loads(data.decode("utf-8"))

            except (OSError, ValueError, EOFError):
                continue

            gid = record.get("id") or path.stem
            games[gid] = game_summary(record)

        return jsonify(games)

    @app.get("/api/game/<gid>/comment")
    def api_game_comments(gid):
        g = _restore_game(gid)
        if not g:
            return jsonify({"error": "no such game"}), 404
        return jsonify({
            "comment": g.get("last_comment"),
            "comments": g.get("comments") or [],
        })

    @app.post("/api/game/<gid>/comment")
    def api_game_comments_after(gid):
        g = _restore_game(gid)
        if not g:
            return jsonify({"error": "no such game"}), 404
        data = request.get_json(force=True, silent=True) or {}
        try:
            after = int(data.get("after", 0))
        except (TypeError, ValueError):
            after = 0
        comments = g.get("comments") or []
        return jsonify({
            "comment": g.get("last_comment"),
            "comments": [c for c in comments if c.get("ply", 0) > after],
            "total": len(comments),
        })

    @app.get("/api/game/<gid>/anal")
    def api_game_anal(gid):
        rec = load_anal(gid)
        if rec is None:
            return jsonify({"error": "no analysis"}), 404
        return jsonify(rec)

    def _restore_game(gid):
        g = _games.get(gid)
        if not g:
            record = _load_game_record(gid)
            if record:
                g = _game_from_record(record)
                if g:
                    _games[gid] = g
        return g


    @app.get("/api/game/<gid>")
    def api_get_game(gid):
        g = _games.get(gid)
        if not g:
            record = _load_game_record(gid)
            if record:
                g = _game_from_record(record)
                if g:
                    _games[gid] = g
                    save_game(g)
        if not g:
            return jsonify({"error": "no such game"}), 404
        advance(g)
        return jsonify(state(g))


    @app.get("/api/game/<gid>/stream")
    def api_game_stream(gid):
        def gen():
            last = None
            last_sent = time.time()
            while True:
                g = _games.get(gid)
                if not g:
                    record = _load_game_record(gid)
                    if record:
                        g = _game_from_record(record)
                        if g:
                            _games[gid] = g
                if not g:
                    yield "event: missing\ndata: {}\n\n"
                    return
                advance(g)
                payload = json.dumps(state(g), ensure_ascii=False)
                if payload != last:
                    last = payload
                    last_sent = time.time()
                    yield f"data: {payload}\n\n"
                elif time.time() - last_sent > 10:
                    last_sent = time.time()
                    yield ": ping\n\n"
                time.sleep(0.4)

        resp = Response(stream_with_context(gen()), mimetype="text/event-stream")
        resp.headers["Cache-Control"] = "no-cache"
        resp.headers["X-Accel-Buffering"] = "no"
        return resp


    @app.post("/api/game/<gid>/move")
    def api_move(gid):
        g = _games.get(gid)
        if not g:
            return jsonify({"error": "no such game"}), 404
        if g["status"] != "playing":
            return jsonify({"error": "game over"}), 400
        if current_side(g)["type"] != "human":
            return jsonify({"error": "not your turn"}), 400
        data = request.get_json(force=True, silent=True) or {}
        try:
            move = chess.Move.from_uci(str(data.get("uci", "")))
        except ValueError:
            return jsonify({"error": "bad uci"}), 400
        if move not in g["board"].legal_moves:
            return jsonify({"error": "illegal move"}), 400
        apply_move(g, move)
        advance(g)
        return jsonify(state(g))
