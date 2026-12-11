"""
Anemometre + girouette ULTIMETER Pro (Peet Bros.) - 4 conducteurs.

Principe (datasheet sec. 5) :
  - Canal Vitesse  (Noir/Jaune)  : 1 impulsion par revolution
  - Canal Direction (Rouge/Vert)  : impulsion dont la position relative dans
    le cycle vitesse code l'azimut.
Algorithme :
  T_ref     : front montant Vitesse N
  T_dir     : 1er front montant Direction apres T_ref
  T_cycle   : front montant Vitesse N+1
  Vitesse  (km/h) = 1.609 / (T_cycle - T_ref)        [1 Hz = 1.609 km/h]
  Direction (deg) = ((T_dir - T_ref)/(T_cycle - T_ref)) * 360

Cablage Pi (BCM) :
  - Vitesse   : GPIO 17 (pull-up interne 10k recommande par datasheet)
  - Direction : GPIO 27
  - Communs (Noir + Rouge) : GND
  Autres conducteurs (Jaune, Vert) : aux GPIO ci-dessus.

Edge detection :
  Avec pull-up interne et reed NO, le repos est HIGH ; la fermeture du
  reed tire la ligne au GND, l'ouverture remonte (front montant). On
  detecte donc RISING comme demande par la datasheet.
"""

import time
import threading
import logging

import RPi.GPIO as GPIO

from config import (
    GPIO_WIND_SPEED, GPIO_WIND_DIR,
    WIND_KMH_PER_HZ, WIND_BOUNCE_MS, WIND_TIMEOUT_S,
)

log = logging.getLogger(__name__)


class WindSensor:
    """Lecture concurrente vitesse + direction.

    Les ISR ecrivent dans des variables protegees par un Lock. Un thread
    de surveillance remet la vitesse a 0 si aucun front n'est arrive
    depuis WIND_TIMEOUT_S (vent calme).
    """

    def __init__(self,
                 pin_speed=GPIO_WIND_SPEED,
                 pin_dir=GPIO_WIND_DIR):
        self._pin_speed = pin_speed
        self._pin_dir   = pin_dir

        self._lock = threading.Lock()
        self._stop = threading.Event()

        # Etat partage
        self._speed_kmh     = 0.0
        self._direction_deg = 0.0
        self._last_period_s = None   # diagnostic

        # Etat de la machine a etats du calcul
        self._t_ref = None  # debut du cycle courant
        self._t_dir = None  # premier front Direction du cycle courant

        # GPIO setup
        GPIO.setmode(GPIO.BCM)
        GPIO.setup(self._pin_speed, GPIO.IN, pull_up_down=GPIO.PUD_UP)
        GPIO.setup(self._pin_dir,   GPIO.IN, pull_up_down=GPIO.PUD_UP)

        self._watchdog = None

    # ------------------------------------------------------------------
    # Cycle de vie
    # ------------------------------------------------------------------
    def start(self):
        GPIO.add_event_detect(self._pin_speed, GPIO.RISING,
                              callback=self._on_speed_edge,
                              bouncetime=WIND_BOUNCE_MS)
        GPIO.add_event_detect(self._pin_dir, GPIO.RISING,
                              callback=self._on_dir_edge,
                              bouncetime=WIND_BOUNCE_MS)
        self._watchdog = threading.Thread(target=self._watchdog_loop,
                                          name="WindWatchdog", daemon=True)
        self._watchdog.start()
        log.info("WindSensor demarre (speed=GPIO%d, dir=GPIO%d)",
                 self._pin_speed, self._pin_dir)

    def stop(self):
        self._stop.set()
        try:
            GPIO.remove_event_detect(self._pin_speed)
            GPIO.remove_event_detect(self._pin_dir)
        except Exception:
            pass

    # ------------------------------------------------------------------
    # ISR (callbacks GPIO)
    # ------------------------------------------------------------------
    def _on_speed_edge(self, _channel):
        """Front montant Vitesse : cloture eventuelle du cycle precedent."""
        now = time.monotonic()
        with self._lock:
            if self._t_ref is not None:
                period = now - self._t_ref
                # Garde-fou : ignorer rebonds residuels (< 16 ms ~ 360 km/h)
                # et periodes trop longues (vent calme).
                if 0.016 < period < WIND_TIMEOUT_S:
                    self._speed_kmh = WIND_KMH_PER_HZ / period
                    self._last_period_s = period
                    if self._t_dir is not None and self._t_dir > self._t_ref:
                        ratio = (self._t_dir - self._t_ref) / period
                        # ratio doit etre dans [0,1] ; sinon ignore
                        if 0.0 <= ratio <= 1.0:
                            self._direction_deg = (ratio * 360.0) % 360.0
            # Reinitialisation pour le cycle suivant
            self._t_ref = now
            self._t_dir = None

    def _on_dir_edge(self, _channel):
        """Front montant Direction : on ne retient que le PREMIER du cycle."""
        now = time.monotonic()
        with self._lock:
            if self._t_ref is not None and self._t_dir is None:
                self._t_dir = now

    # ------------------------------------------------------------------
    # Watchdog "vent calme"
    # ------------------------------------------------------------------
    def _watchdog_loop(self):
        while not self._stop.wait(1.0):
            with self._lock:
                if (self._t_ref is not None and
                        time.monotonic() - self._t_ref > WIND_TIMEOUT_S):
                    self._speed_kmh = 0.0

    # ------------------------------------------------------------------
    # API publique
    # ------------------------------------------------------------------
    def get_data(self):
        """Retourne un dict avec les dernieres valeurs (atomique)."""
        with self._lock:
            return {
                "speed_kmh":     round(self._speed_kmh, 2),
                "direction_deg": round(self._direction_deg, 1),
                "last_period_s": self._last_period_s,
            }
