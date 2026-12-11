"""
Test module GNSS CAM-M8 - format standard.

Affichage identique au cahier des charges :

======================================
           POSITION GNSS
======================================
Date UTC        : 20/05/2026
Heure UTC       : 01:53:38 UTC
Latitude        : 49.241432°
Longitude       : 4.059115°
Vitesse         : 0.787 nœuds
Vitesse         : 1.458 km/h
Altitude        : 124.1 m
Satellites      : 07
Précision HDOP  : 1.60 (Très bonne)
======================================

Conditions de test :
  - L'antenne integree doit voir le ciel ou etre pres d'une fenetre.
  - Le 1er fix peut prendre 30-45s en demarrage froid (datasheet sec. 1.3).

Usage : python3 -m tests.test_gnss
"""

import sys
import os
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from sensors.gnss import GNSSReader


def main():
    gnss = GNSSReader()
    gnss.start()

    print("======================================")
    print("      LECTURE GNSS DÉMARRÉE")
    print("======================================")
    print("(Ctrl+C pour quitter)")
    print("(Le 1er fix peut prendre jusqu'à 45 s)\n")

    try:
        t0 = time.time()
        first_fix_announced = False

        while True:
            d = gnss.get_data()
            fix = d["fix_quality"]

            # Annonce du 1er fix
            if fix > 0 and not first_fix_announced:
                first_fix_announced = True
                elapsed = time.time() - t0
                print(f"\n>>> 1er fix obtenu en {elapsed:.1f} s <<<")

            # Affichage formate si on a une position
            if fix > 0 and d["latitude"] is not None:
                gnss.print_position()
            else:
                # En attente du fix : affichage de progression
                elapsed = time.time() - t0
                print(f"... en recherche (Sat vus={d['num_sat']}, "
                      f"fix={fix}, écoulé={elapsed:.0f}s)")

            # Cadence d'affichage : 1 mise a jour / s (les trames GGA arrivent
            # a la meme cadence, donc on ne perd pas d'information).
            time.sleep(1.0)

    except KeyboardInterrupt:
        print("\nArrêt du programme.")
    finally:
        gnss.stop()


if __name__ == "__main__":
    main()