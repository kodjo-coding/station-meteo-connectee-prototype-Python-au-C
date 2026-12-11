"""
Persistance SQLite des mesures. Schema etendu pour inclure HDOP et
vitesse GNSS en km/h. Migration automatique des bases existantes
via ALTER TABLE ADD COLUMN tolerant aux doublons.
"""

import os
import time
import sqlite3
import threading
import logging

log = logging.getLogger(__name__)


SCHEMA = """
CREATE TABLE IF NOT EXISTS measurements (
    id                 INTEGER PRIMARY KEY AUTOINCREMENT,
    timestamp          REAL    NOT NULL,
    temperature_c      REAL,
    humidity_pct       REAL,
    wind_speed_kmh     REAL,
    wind_direction_deg REAL,
    rain_mm_total      REAL,
    rain_rate_mmh      REAL,
    latitude           REAL,
    longitude          REAL,
    altitude_m         REAL,
    fix_quality        INTEGER,
    num_satellites     INTEGER,
    hdop               REAL,
    gnss_speed_knots   REAL,
    gnss_speed_kmh     REAL
);
CREATE INDEX IF NOT EXISTS idx_measurements_ts
    ON measurements(timestamp);
"""

# Colonnes a ajouter sur les bases preexistantes (migration douce)
MIGRATIONS = [
    "ALTER TABLE measurements ADD COLUMN hdop             REAL",
    "ALTER TABLE measurements ADD COLUMN gnss_speed_knots REAL",
    "ALTER TABLE measurements ADD COLUMN gnss_speed_kmh   REAL",
]


class WeatherDatabase:
    """Helper SQLite thread-safe (verrou Python en plus du verrou SQLite)."""

    def __init__(self, db_path):
        self._db_path = db_path
        os.makedirs(os.path.dirname(db_path) or ".", exist_ok=True)
        self._lock = threading.Lock()
        self._init_db()

    def _connect(self):
        return sqlite3.connect(self._db_path, check_same_thread=False)

    def _init_db(self):
        with self._lock, self._connect() as conn:
            conn.executescript(SCHEMA)
            # Migrations : on ignore l'erreur si la colonne existe deja
            for sql in MIGRATIONS:
                try:
                    conn.execute(sql)
                except sqlite3.OperationalError as e:
                    if "duplicate column name" not in str(e).lower():
                        log.warning("Migration : %s -> %s", sql, e)
            conn.commit()

    # ------------------------------------------------------------------
    def insert(self, m: dict):
        cols = ("timestamp", "temperature_c", "humidity_pct",
                "wind_speed_kmh", "wind_direction_deg",
                "rain_mm_total", "rain_rate_mmh",
                "latitude", "longitude", "altitude_m",
                "fix_quality", "num_satellites",
                "hdop", "gnss_speed_knots", "gnss_speed_kmh")
        values = tuple(m.get(c) for c in cols)
        sql = (f"INSERT INTO measurements ({','.join(cols)}) "
               f"VALUES ({','.join('?'*len(cols))})")
        with self._lock, self._connect() as conn:
            conn.execute(sql, values)
            conn.commit()

    # ------------------------------------------------------------------
    def query_recent(self, hours: float = 24.0, limit: int = 5000):
        end = time.time()
        start = end - hours * 3600.0
        return self.query_range(start, end, limit)

    def query_range(self, start_ts: float, end_ts: float, limit: int = 5000):
        sql = ("SELECT * FROM measurements "
               "WHERE timestamp BETWEEN ? AND ? "
               "ORDER BY timestamp ASC LIMIT ?")
        with self._lock, self._connect() as conn:
            conn.row_factory = sqlite3.Row
            cur = conn.execute(sql, (start_ts, end_ts, limit))
            return [dict(r) for r in cur.fetchall()]

    def latest(self):
        sql = "SELECT * FROM measurements ORDER BY timestamp DESC LIMIT 1"
        with self._lock, self._connect() as conn:
            conn.row_factory = sqlite3.Row
            cur = conn.execute(sql)
            row = cur.fetchone()
            return dict(row) if row else None

    def purge_older_than(self, days: float):
        cutoff = time.time() - days * 86400
        sql = "DELETE FROM measurements WHERE timestamp < ?"
        with self._lock, self._connect() as conn:
            cur = conn.execute(sql, (cutoff,))
            conn.commit()
            return cur.rowcount
