"""
Test pluviometre PRONAMIC 9602.

Mode operatoire :
  - Lever et basculer manuellement le godet plusieurs fois.
  - Chaque basculement => incrementation du compteur "tips_total".
  - Verifier la coherence : N basculements = N * MM_PER_TIP mm.
  - Calibration possible : verser une quantite connue d'eau et compter
    les tips, puis ajuster RAIN_MM_PER_TIP dans config.py.

Usage : python3 -m tests.test_rain
"""

import sys
import os
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import RPi.GPIO as GPIO
from sensors.rain import RainSensor


def main():
    rain = RainSensor()
    rain.start()
    print("Test pluviometre - basculer le godet, Ctrl+C pour quitter\n")
    print(f"{'Tips total':>10} | {'mm total':>10} | {'Tips/min':>9} | {'mm/h':>8}")
    print("-" * 48)
    try:
        last_total = 0
        last_t = time.monotonic()
        while True:
            time.sleep(5.0)
            d = rain.get_data()
            now = time.monotonic()
            elapsed = now - last_t
            new_tips = d["tips_total"] - last_total
            tips_per_min = (new_tips / elapsed) * 60.0 if elapsed > 0 else 0.0
            mm_per_h = tips_per_min * 60.0 * rain.mm_per_tip
            last_total = d["tips_total"]
            last_t = now
            print(f"{d['tips_total']:>10d} | {d['mm_total']:>10.2f} | "
                  f"{tips_per_min:>9.2f} | {mm_per_h:>8.2f}", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        rain.stop()
        GPIO.cleanup()


if __name__ == "__main__":
    main()
