"""
Point d'entree : initialise les capteurs, l'agregateur, la base et le
serveur Flask, puis lance toutes les taches.

Architecture (cf. ARCHITECTURE.md) :
  - 4 threads "capteur"   : wind, gnss, sht30, rain
  - 1 thread "logger"     : insertion DB toutes les 60 s
  - 1 thread Flask        : serveur web (multi-thread interne)
  - thread principal      : attente d'arret (Ctrl-C / SIGTERM)
"""

import logging
import signal
import threading
import time

import RPi.GPIO as GPIO

from config import (
    DB_PATH, LOG_PERIOD_S, WEB_HOST, WEB_PORT,
)
from sensors.wind import WindSensor
from sensors.gnss import GNSSReader
from sensors.sht30 import SHT30
from sensors.rain  import RainSensor
from storage.database import WeatherDatabase
from web.server import create_app


logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(threadName)-14s] %(levelname)s %(name)s : %(message)s",
)
log = logging.getLogger("main")


# ---------------------------------------------------------------------------
class StateAggregator:
    """Lecture atomique du dernier snapshot de tous les capteurs."""

    def __init__(self, wind, gnss, sht, rain):
        self.wind = wind
        self.gnss = gnss
        self.sht  = sht
        self.rain = rain
        self._lock = threading.Lock()
        self._latest_rate_mmh = 0.0

    def update_rain_rate(self, mmh):
        with self._lock:
            self._latest_rate_mmh = mmh

    def snapshot(self):
        w = self.wind.get_data()
        g = self.gnss.get_data()
        t = self.sht.get_data()
        r = self.rain.get_data()
        with self._lock:
            rate = self._latest_rate_mmh

        return {
            "timestamp":           time.time(),

            # SHT30
            "temperature_c":       t["temperature_c"],
            "humidity_pct":        t["humidity_pct"],

            # Vent
            "wind_speed_kmh":      w["speed_kmh"],
            "wind_direction_deg":  w["direction_deg"],

            # Pluie
            "rain_mm_total":       r["mm_total"],
            "rain_rate_mmh":       round(rate, 2),

            # GNSS - valeurs brutes
            "latitude":            g["latitude"],
            "longitude":           g["longitude"],
            "altitude_m":          g["altitude_m"],
            "fix_quality":         g["fix_quality"],
            "num_satellites":      g["num_sat"],
            "hdop":                g["hdop"],
            "gnss_speed_knots":    g["speed_knots"],
            "gnss_speed_kmh":      g["speed_kmh"],

            # GNSS - valeurs formatees pour l'affichage web
            "date_utc":            g["date_fmt"],
            "time_utc":            g["time_utc_fmt"],
            "hdop_quality":        g["hdop_quality"],
        }
# ---------------------------------------------------------------------------
def logger_loop(stop_event, state, rain, db, period=LOG_PERIOD_S):
    """Logger periodique : reset du compteur de pluie + insert DB."""
    last_t = time.monotonic()
    while not stop_event.wait(period):
        now = time.monotonic()
        elapsed = now - last_t
        last_t = now

        tips = rain.reset_period()
        rate_mmh = (tips * rain.mm_per_tip) / (elapsed / 3600.0) if elapsed > 0 else 0.0
        state.update_rain_rate(rate_mmh)

        snap = state.snapshot()
        try:
            db.insert(snap)
            log.info("DB insert : T=%s degC RH=%s%% V=%s km/h Pluie=%s mm",
                     snap["temperature_c"], snap["humidity_pct"],
                     snap["wind_speed_kmh"], snap["rain_mm_total"])
        except Exception as e:
            log.error("Insertion DB echouee : %s", e)


# ---------------------------------------------------------------------------
def main():
    log.info("=== Demarrage station meteo ===")
    GPIO.setwarnings(False)

    # Capteurs
    wind = WindSensor()
    rain = RainSensor()
    sht  = SHT30()
    try:
        gnss = GNSSReader()
        gnss.start()
    except Exception as e:
        log.warning("GNSS indisponible (%s) : on continue sans.", e)
        gnss = _DummyGNSS()

    wind.start()
    rain.start()
    sht.start()

    # Stockage + agregateur
    db = WeatherDatabase(DB_PATH)
    state = StateAggregator(wind, gnss, sht, rain)

    stop_event = threading.Event()
    t_logger = threading.Thread(
        target=logger_loop, args=(stop_event, state, rain, db),
        name="Logger", daemon=True)
    t_logger.start()

    # Signal handlers (Ctrl-C, systemd stop)
    def _on_signal(signum, _frame):
        log.info("Signal %d recu, arret en cours...", signum)
        stop_event.set()
    signal.signal(signal.SIGINT,  _on_signal)
    signal.signal(signal.SIGTERM, _on_signal)

    # Serveur web (bloquant, sur le thread principal)
    app = create_app(state, db)
    try:
        app.run(host=WEB_HOST, port=WEB_PORT, threaded=True,
                use_reloader=False)
    finally:
        stop_event.set()
        wind.stop(); rain.stop(); sht.stop()
        try: gnss.stop()
        except Exception: pass
        GPIO.cleanup()
        log.info("Arret termine.")


class _DummyGNSS:
    """Substitut si l'UART n'est pas disponible (developpement)."""
    def get_data(self):
        return {"lat": None, "lon": None, "alt": None,
                "speed_knots": None, "time_utc": None, "date": None,
                "fix_quality": 0, "num_sat": 0}
    def stop(self): pass


if __name__ == "__main__":
    main()
