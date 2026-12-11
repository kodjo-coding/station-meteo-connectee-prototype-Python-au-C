"""
Serveur web Flask :
  - GET /             : tableau de bord temps reel (auto-rafraichi)
  - GET /history      : graphiques historiques
  - GET /api/current  : JSON dernier snapshot
  - GET /api/history  : JSON serie temporelle (param hours, defaut 24)
"""

import logging
from flask import Flask, jsonify, render_template, request

log = logging.getLogger(__name__)


def create_app(state, database):
    """Construit l'application Flask. 'state' expose snapshot()."""
    app = Flask(__name__,
                template_folder="templates",
                static_folder="static")

    @app.route("/")
    def index():
        return render_template("index.html")

    @app.route("/history")
    def history():
        return render_template("history.html")

    # --- API JSON ----------------------------------------------------
    @app.route("/api/current")
    def api_current():
        return jsonify(state.snapshot())

    @app.route("/api/history")
    def api_history():
        try:
            hours = float(request.args.get("hours", 24))
        except ValueError:
            hours = 24.0
        hours = max(0.1, min(hours, 24 * 30))  # borne 30 jours
        rows = database.query_recent(hours=hours)
        return jsonify(rows)

    return app
