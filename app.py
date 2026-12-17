from flask import Flask

from server.bots import load_bots, load_commentators
from server.routes import register_routes

app = Flask(__name__, static_folder=None)

register_routes(app)

if __name__ == "__main__":
    load_bots()
    load_commentators()
    app.run(host="0.0.0.0", port=5001, debug=True, use_reloader=False, threaded=True)
