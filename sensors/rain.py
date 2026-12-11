"""
Pluviometre PRONAMIC a auget basculeur (PCB 9602).

Cablage retenu : terminaux 3-4 (NO - normalement ouvert), avec pull-up
interne du Pi. A chaque basculement d'auget, le reed se ferme brievement
=> front descendant sur la GPIO.

Filtrage :
  - Bouncetime materiel via RPi.GPIO (200 ms recommande par datasheet).
  - Verification logicielle complementaire.

Conversion :
  Volume d'eau collecte par basculement = RAIN_MM_PER_TIP (defaut 0.2 mm,
  a calibrer avec le godet livre par PRONAMIC).
"""

import time
import threading
import logging

import RPi.GPIO as GPIO

from config import GPIO_RAIN, RAIN_MM_PER_TIP, RAIN_BOUNCE_MS

log = logging.getLogger(__name__)


class RainSensor:
    """Compteur d'augets basculeurs.

    L'objet maintient :
      - tips_total          : compteur cumule depuis demarrage
      - tips_period         : compteur partiel pour calculer un taux mm/h ;
                              remis a zero par reset_period() (appele par le
                              thread Logger).
    """

    def __init__(self, pin=GPIO_RAIN, mm_per_tip=RAIN_MM_PER_TIP):
        self._pin = pin
        self._mm_per_tip = mm_per_tip

        self._lock = threading.Lock()
        self._tips_total  = 0
        self._tips_period = 0
        self._last_tip_t  = 0.0     # debouncing logiciel supplementaire

        GPIO.setmode(GPIO.BCM)
        GPIO.setup(self._pin, GPIO.IN, pull_up_down=GPIO.PUD_UP)

    # ------------------------------------------------------------------
    def start(self):
        GPIO.add_event_detect(self._pin, GPIO.FALLING,
                              callback=self._on_tip,
                              bouncetime=RAIN_BOUNCE_MS)
        log.info("RainSensor demarre (GPIO%d, %.2f mm/auget)",
                 self._pin, self._mm_per_tip)

    def stop(self):
        try:
            GPIO.remove_event_detect(self._pin)
        except Exception:
            pass

    # ------------------------------------------------------------------
    def _on_tip(self, _channel):
        now = time.monotonic()
        # Filtre logiciel additionnel (le bouncetime de RPi.GPIO est deja la,
        # mais une marge supplementaire ne fait pas de mal).
        if now - self._last_tip_t < (RAIN_BOUNCE_MS / 1000.0):
            return
        self._last_tip_t = now
        with self._lock:
            self._tips_total  += 1
            self._tips_period += 1

    # ------------------------------------------------------------------
    def get_data(self):
        """Retourne le cumul total + cumul partiel courant."""
        with self._lock:
            return {
                "tips_total":   self._tips_total,
                "mm_total":     round(self._tips_total * self._mm_per_tip, 2),
                "tips_period":  self._tips_period,
                "mm_period":    round(self._tips_period * self._mm_per_tip, 2),
            }

    def reset_period(self):
        """Vide le compteur de periode et retourne le nombre de tips."""
        with self._lock:
            n = self._tips_period
            self._tips_period = 0
            return n

    @property
    def mm_per_tip(self):
        return self._mm_per_tip
