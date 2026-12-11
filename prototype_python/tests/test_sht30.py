"""
Test capteur SHT30 (T + RH) sur I2C.

Verification preliminaire :
  $ sudo i2cdetect -y 1
  Le capteur doit apparaitre a l'adresse 0x44 (ou 0x45 selon ADDR).

Test :
  - Souffler doucement sur le capteur : RH augmente rapidement (jusqu'a +30 %).
  - Toucher le capteur : T augmente legerement.
  - Plage attendue : T -45 a +130 degC, RH 0 a 100 %.

Usage : python3 -m tests.test_sht30
"""

import sys
import os
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from sensors.sht30 import SHT30


def main():
    sht = SHT30(period_s=1.0)
    sht.start()
    print("Test SHT30 - Ctrl+C pour quitter\n")
    print(f"{'Temperature (degC)':>20} | {'Humidite (%)':>14}")
    print("-" * 38)
    try:
        while True:
            d = sht.get_data()
            t = d["temperature_c"]
            h = d["humidity_pct"]
            t_str = f"{t:>20.2f}" if t is not None else f"{'--':>20}"
            h_str = f"{h:>14.1f}" if h is not None else f"{'--':>14}"
            print(f"{t_str} | {h_str}", flush=True)
            time.sleep(1.0)
    except KeyboardInterrupt:
        pass
    finally:
        sht.stop()


if __name__ == "__main__":
    main()
