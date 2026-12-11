"""
Test capteur de vent.
Affiche en continu vitesse + direction. Pour tester :
  - Faire tourner les coupelles a la main lentement (vitesse faible).
  - Tourner manuellement la girouette pour verifier les 4 cardinaux :
        Nord  -> ~  0 deg     Est   -> ~ 90 deg
        Sud   -> ~180 deg     Ouest -> ~270 deg
  - Verifier que la vitesse decroit puis tombe a 0 a l'arret.

Usage : python3 -m tests.test_wind   (depuis la racine du projet)
"""

import sys
import os
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import RPi.GPIO as GPIO
from sensors.wind import WindSensor


def main():
    wind = WindSensor()
    wind.start()
    print("Test anemometre+girouette ULTIMETER Pro - Ctrl+C pour quitter\n")
    print(f"{'Vitesse (km/h)':>15} | {'Direction':>10} | {'Periode (s)':>12}")
    print("-" * 46)
    try:
        while True:
            d = wind.get_data()
            period = d["last_period_s"]
            period_str = f"{period:.3f}" if period else "  -  "
            cardinal = _cardinal(d["direction_deg"])
            print(f"{d['speed_kmh']:>15.2f} | "
                  f"{d['direction_deg']:>5.1f} {cardinal:>3} | "
                  f"{period_str:>12}", flush=True)
            time.sleep(1.0)
    except KeyboardInterrupt:
        pass
    finally:
        wind.stop()
        GPIO.cleanup()


def _cardinal(deg):
    if deg is None:
        return "?"
    pts = ["N", "NE", "E", "SE", "S", "SO", "O", "NO"]
    return pts[int((deg + 22.5) // 45) % 8]


if __name__ == "__main__":
    main()
