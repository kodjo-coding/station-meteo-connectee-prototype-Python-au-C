# Station meteo Raspberry Pi 3 B+ - version C

Reecriture complete en C de la station meteo. Memes capteurs, meme protocole,
**meme schema de base de donnees** (compatible avec la version Python : on
peut alterner les deux executables sur la meme `weather.db`), memes pages web.

## Materiel

| Capteur                      | Reference        | Interface | Pin Pi (BCM)         |
|------------------------------|------------------|-----------|----------------------|
| Anemometre + girouette       | Ultimeter Pro    | 2x reed   | GPIO 17 + 27         |
| GNSS (position + heure)      | u-blox CAM-M8    | UART      | /dev/serial0         |
| Temperature + humidite       | Sensirion SHT30  | I2C       | 0x44 (bus 1)         |
| Pluviometre a auget          | PRONAMIC 9602    | reed      | GPIO 22              |

Schemas detailles : [docs/WIRING.md](docs/WIRING.md).
Architecture des taches : [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## Etapes a suivre, du clonage au premier `http://...`

### Etape 1 - Activer les peripheriques sur le Pi

Une seule fois sur la carte SD :

```bash
sudo raspi-config
#   Interface Options -> I2C    : Enable
#   Interface Options -> Serial : Login shell : NO
#                                 Serial port hardware : YES
sudo reboot
```

Verifier :

```bash
ls /dev/i2c-1 /dev/serial0       # les deux fichiers doivent exister
ls /dev/gpiochip0                # libgpiod : present par defaut
```

### Etape 2 - Installer les dependances de compilation

Toutes disponibles dans les depots officiels Raspberry Pi OS (Bullseye/Bookworm) :

```bash
sudo apt update
sudo apt install -y \
    build-essential \
    libgpiod-dev \
    libsqlite3-dev \
    libmicrohttpd-dev \
    i2c-tools
```

`gcc`, `make` et `pthread` sont fournis par `build-essential`.

### Etape 3 - Cabler les capteurs

Voir [docs/WIRING.md](docs/WIRING.md). Verifications rapides :

```bash
sudo i2cdetect -y 1                 # le 0x44 doit apparaitre
gpioinfo gpiochip0 | head -25       # liste des broches
cat /dev/serial0                    # doit afficher des trames $GxRMC, $GxGGA
```

### Etape 4 - Compiler

Depuis la racine du projet :

```bash
make                # produit ./weather_station
make tests          # produit test_wind, test_gnss, test_sht30, test_rain
```

En cas d'erreur sur libgpiod, le paquet doit etre `libgpiod-dev` (le runtime
seul s'appelle `libgpiod2`).

### Etape 5 - Tester chaque capteur individuellement

L'acces aux GPIO et a l'I2C necessite generalement les droits root sur le Pi
(ou l'appartenance aux groupes `gpio`, `i2c`, `dialout`).

```bash
sudo ./test_sht30           # T/RH toutes les secondes
sudo ./test_gnss            # position + heure ; 1er fix en 30-45 s
sudo ./test_wind            # tourner les coupelles + la girouette a la main
sudo ./test_rain            # basculer manuellement le godet
```

### Etape 6 - Lancer la station complete (mode "developpement")

```bash
sudo mkdir -p /var/lib/weather
sudo chown $USER /var/lib/weather    # pour ne plus avoir besoin de sudo
./weather_station                    # ou : sudo ./weather_station
```

Puis ouvrir dans un navigateur : `http://<ip-du-pi>:8080`.

L'IP du Pi se trouve avec `hostname -I` ou `ip a show wlan0`.

### Etape 7 (optionnelle) - Activer le mode point d'acces Wi-Fi

```bash
cd scripts
sudo ./setup_wifi_ap.sh
sudo reboot
```

Apres le redemarrage : un Wi-Fi `meteo-station` apparait, mot de passe
`meteo1234`. Le Pi a alors l'IP `192.168.4.1` et la station est accessible
sur `http://192.168.4.1:8080`.

### Etape 8 (optionnelle) - Demarrage automatique au boot

```bash
sudo make install                         # binaire + pages dans /usr/local
sudo ./scripts/install_service.sh         # installe le service systemd
sudo journalctl -u weather-station.service -f   # voir les logs en temps reel
```

Le service redemarre automatiquement en cas de crash et au boot du Pi.

---

## Structure du depot

```
weather_station_c/
|-- Makefile                    # cibles : all, tests, install, clean
|-- README.md                   # ce fichier
|-- src/
|   |-- config.h                # constantes hardware/logiciel
|   |-- wind.h/c                # ULTIMETER Pro : 2 IRQ + dephasage
|   |-- gnss.h/c                # CAM-M8 : termios + parser NMEA
|   |-- sht30.h/c               # SHT30 : ioctl I2C + CRC8
|   |-- rain.h/c                # PRONAMIC : 1 IRQ + compteur
|   |-- state.h/c               # agregateur de snapshot
|   |-- database.h/c            # SQLite (memes tables que la version Python)
|   |-- webserver.h/c           # libmicrohttpd + JSON manuel
|   `-- main.c                  # orchestrateur
|-- web/
|   |-- index.html              # tableau de bord temps reel
|   |-- history.html            # graphiques (Chart.js)
|   `-- style.css
|-- tests/
|   |-- test_wind.c
|   |-- test_gnss.c
|   |-- test_sht30.c
|   `-- test_rain.c
|-- scripts/
|   |-- setup_wifi_ap.sh
|   `-- install_service.sh
`-- docs/
    |-- ARCHITECTURE.md
    `-- WIRING.md
```

## API HTTP

Identique a la version Python (interchangeable cote client) :

| Methode | Route                  | Description                                 |
|---------|------------------------|---------------------------------------------|
| GET     | `/`                    | Tableau de bord HTML (auto-refresh 2 s)     |
| GET     | `/history`             | Graphiques de l'historique                  |
| GET     | `/style.css`           | Feuille de styles                           |
| GET     | `/api/current`         | JSON dernier snapshot                       |
| GET     | `/api/history?hours=N` | JSON serie temporelle (N <= 720 h)          |

## Compatibilite avec la version Python

- **Base de donnees** : meme schema SQL (table `measurements` + index sur
  `timestamp`). La meme `weather.db` peut etre lue/ecrite par les deux
  binaires.
- **Format JSON** : memes cles, memes types. Les memes pages HTML peuvent
  etre servies par l'un ou l'autre.
- **Configuration Wi-Fi AP / systemd** : identique.

## Depannage rapide

| Symptome                                        | Cause / solution                                  |
|------------------------------------------------|---------------------------------------------------|
| `gpiod_chip_open: Permission denied`           | Lancer en root ou ajouter l'utilisateur au groupe `gpio` |
| `i2cdetect` montre rien a 0x44                  | I2C non active, mauvais cablage, mauvaise alim    |
| GNSS reste en `Sat=0`                           | Antenne sans vue du ciel, UART non liberee        |
| `wind` reste a 0 km/h                           | Pull-up non active, mauvaise broche, fil debranche |
| Le serveur web ne demarre pas (port 8080 deja utilise) | Modifier `WEB_PORT` dans `src/config.h` et recompiler |
