"""
Lecture du module u-blox CAM-M8 (UART 9600 8N1).

Le CAM-M8 envoie par defaut les trames NMEA 0183 v4.0 :
  GGA, GLL, GSA, GSV, RMC, VTG, TXT  (datasheet sec. 8).

On parse :
  - RMC : date, heure, position, vitesse (noeuds)
  - GGA : qualite du fix, satellites, HDOP, altitude

Sortie standard formatee (cf. print_position()) :
  Date UTC        : DD/MM/YYYY
  Heure UTC       : HH:MM:SS UTC
  Latitude        : XX.XXXXXX deg
  Longitude       : X.XXXXXX deg
  Vitesse         : X.XXX noeuds
  Vitesse         : X.XXX km/h
  Altitude        : XXX.X m
  Satellites      : NN
  Precision HDOP  : X.XX (qualite)
"""

import time
import threading
import logging

import serial

from config import GNSS_PORT, GNSS_BAUDRATE

log = logging.getLogger(__name__)

# Conversion noeuds -> km/h (1 noeud = 1 mille marin / h = 1.852 km/h)
KNOTS_TO_KMH = 1.852


# ---------------------------------------------------------------------------
# Helpers de parsing et de formatage (fonctions module, testables isolement)
# ---------------------------------------------------------------------------
def _nmea_checksum_ok(sentence: str) -> bool:
    """Verifie le checksum XOR des trames NMEA ($....*HH)."""
    if not sentence.startswith("$") or "*" not in sentence:
        return False
    body, _, hexsum = sentence[1:].rpartition("*")
    if len(hexsum) < 2:
        return False
    calc = 0
    for c in body:
        calc ^= ord(c)
    try:
        return calc == int(hexsum[:2], 16)
    except ValueError:
        return False


def nmea_to_decimal(coord, hemi):
    """Convertit le format NMEA "ddmm.mmmm" + hemisphere -> degres decimaux signes.

    Latitude :
        4914.48863, 'N'  -> 49.241477
    Longitude :
        00403.55158, 'E' ->  4.059193
    Sud / Ouest -> valeur negative.
    """
    try:
        if not coord:
            return None

        if hemi in ("N", "S"):           # latitude : 2 chiffres de degres
            degrees = int(coord[:2])
            minutes = float(coord[2:])
        elif hemi in ("E", "W"):         # longitude : 3 chiffres de degres
            degrees = int(coord[:3])
            minutes = float(coord[3:])
        else:
            return None

        decimal = degrees + minutes / 60.0
        if hemi in ("S", "W"):
            decimal = -decimal
        return decimal
    except (ValueError, IndexError):
        return None


def format_utc_time(raw_time):
    """'010813.00' -> '01:08:13 UTC'."""
    try:
        if not raw_time or len(raw_time) < 6:
            return "Inconnue"
        return f"{raw_time[0:2]}:{raw_time[2:4]}:{raw_time[4:6]} UTC"
    except Exception:
        return "Erreur"


def format_date(raw_date):
    """'200526' -> '20/05/2026'."""
    try:
        if not raw_date or len(raw_date) != 6:
            return "Inconnue"
        return f"{raw_date[0:2]}/{raw_date[2:4]}/20{raw_date[4:6]}"
    except Exception:
        return "Erreur"


def hdop_quality(hdop):
    """Categorise la valeur de HDOP (Horizontal Dilution Of Precision).

    < 1   : Excellente
    1-2   : Tres bonne
    2-5   : Bonne
    5-10  : Moyenne
    > 10  : Faible
    """
    try:
        h = float(hdop)
        if h < 1:   return "Excellente"
        if h < 2:   return "Très bonne"
        if h < 5:   return "Bonne"
        if h < 10:  return "Moyenne"
        return "Faible"
    except Exception:
        return "Inconnue"


# ---------------------------------------------------------------------------
# Thread de lecture continue
# ---------------------------------------------------------------------------
class GNSSReader:
    """Thread de lecture continue du port serie + parsing NMEA."""

    def __init__(self, port=GNSS_PORT, baudrate=GNSS_BAUDRATE):
        self._port = port
        self._baudrate = baudrate

        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._thread = None
        self._serial = None

        # Etat partage : valeurs brutes + valeurs formatees pour l'affichage
        self._data = {
            # --- Position --------------------------------------------------
            "latitude":      None,
            "longitude":     None,
            "altitude_m":    None,

            # --- Vitesse ---------------------------------------------------
            "speed_knots":   None,
            "speed_kmh":     None,

            # --- Temps -----------------------------------------------------
            "time_utc":      None,        # brut "hhmmss.ss"
            "date":          None,        # brut "ddmmyy"
            "time_utc_fmt":  "Inconnue",  # "HH:MM:SS UTC"
            "date_fmt":      "Inconnue",  # "DD/MM/YYYY"

            # --- Qualite du fix --------------------------------------------
            "fix_quality":   0,
            "num_sat":       0,
            "hdop":          None,
            "hdop_quality":  "Inconnue",
        }

    # ------------------------------------------------------------------
    def start(self):
        try:
            self._serial = serial.Serial(self._port, self._baudrate, timeout=1)
        except Exception as e:
            log.error("Impossible d'ouvrir %s : %s", self._port, e)
            raise
        self._thread = threading.Thread(target=self._loop,
                                        name="GNSSReader", daemon=True)
        self._thread.start()
        log.info("GNSSReader demarre sur %s @ %d", self._port, self._baudrate)

    def stop(self):
        self._stop.set()
        if self._thread:
            self._thread.join(timeout=2)
        if self._serial:
            try:
                self._serial.close()
            except Exception:
                pass

    # ------------------------------------------------------------------
    def _loop(self):
        while not self._stop.is_set():
            try:
                raw = self._serial.readline()
                if not raw:
                    continue
                line = raw.decode("utf-8", errors="ignore").strip()
                if not line:
                    continue
                if not _nmea_checksum_ok(line):
                    continue
                self._parse(line)
            except Exception as e:
                log.warning("Erreur lecture GNSS : %s", e)
                time.sleep(0.5)

    # ------------------------------------------------------------------
    # Parsers (les talkers du M8 sont GP, GL, GA, GB, GN selon constellation)
    # ------------------------------------------------------------------
    def _parse(self, sentence):
        parts = sentence.split(",")
        if not parts:
            return
        msg = parts[0]
        if msg in ("$GNRMC", "$GPRMC", "$GLRMC", "$GARMC", "$GBRMC"):
            self._parse_rmc(parts)
        elif msg in ("$GNGGA", "$GPGGA", "$GLGGA", "$GAGGA", "$GBGGA"):
            self._parse_gga(parts)

    def _parse_rmc(self, p):
        # $xxRMC, time, status, lat, NS, lon, EW, speed, course, date, ...
        if len(p) < 10:
            return
        if p[2] != "A":          # 'V' = void (pas de fix valide)
            return
        try:
            time_utc    = p[1] or None
            lat         = nmea_to_decimal(p[3], p[4])
            lon         = nmea_to_decimal(p[5], p[6])
            speed_knots = float(p[7]) if p[7] else 0.0
            speed_kmh   = speed_knots * KNOTS_TO_KMH
            date_raw    = p[9] or None
        except ValueError:
            return

        with self._lock:
            self._data.update({
                "latitude":     lat,
                "longitude":    lon,
                "speed_knots":  speed_knots,
                "speed_kmh":    speed_kmh,
                "time_utc":     time_utc,
                "date":         date_raw,
                "time_utc_fmt": format_utc_time(time_utc),
                "date_fmt":     format_date(date_raw),
            })

    def _parse_gga(self, p):
        # $xxGGA, time, lat, NS, lon, EW, fix, sats, hdop, alt, M, ...
        if len(p) < 10:
            return
        try:
            quality = int(p[6])      if p[6] else 0
            num_sat = int(p[7])      if p[7] else 0
            hdop    = float(p[8])    if p[8] else None
            alt     = float(p[9])    if p[9] else None
        except ValueError:
            return

        with self._lock:
            self._data["fix_quality"] = quality
            self._data["num_sat"]     = num_sat
            if hdop is not None:
                self._data["hdop"]         = hdop
                self._data["hdop_quality"] = hdop_quality(hdop)
            if alt is not None:
                self._data["altitude_m"] = alt

    # ------------------------------------------------------------------
    # API publique
    # ------------------------------------------------------------------
    def get_data(self):
        with self._lock:
            return dict(self._data)

    def print_position(self):
        """Affiche la position courante dans le format standard."""
        d = self.get_data()

        print("\n======================================")
        print("           POSITION GNSS")
        print("======================================")

        print(f"Date UTC        : {d['date_fmt']}")
        print(f"Heure UTC       : {d['time_utc_fmt']}")
        print()

        if d["latitude"] is not None:
            print(f"Latitude        : {d['latitude']:.6f}°")
        else:
            print("Latitude        : Inconnue")

        if d["longitude"] is not None:
            print(f"Longitude       : {d['longitude']:.6f}°")
        else:
            print("Longitude       : Inconnue")
        print()

        knots = d["speed_knots"] if d["speed_knots"] is not None else 0.0
        kmh   = d["speed_kmh"]   if d["speed_kmh"]   is not None else 0.0
        print(f"Vitesse         : {knots:.3f} nœuds")
        print(f"Vitesse         : {kmh:.3f} km/h")
        print()

        if d["altitude_m"] is not None:
            print(f"Altitude        : {d['altitude_m']:.1f} m")
        else:
            print("Altitude        : Inconnue")

        print(f"Satellites      : {d['num_sat']:02d}")

        if d["hdop"] is not None:
            print(f"Précision HDOP  : {d['hdop']:.2f} ({d['hdop_quality']})")
        else:
            print(f"Précision HDOP  : Inconnue")

        print("======================================")