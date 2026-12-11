# Station meteo Raspberry Pi 3 B+

Station meteo complete connectee : temperature, humidite, vitesse + direction
du vent, pluviometrie, position GNSS. Acces aux donnees en temps reel et a
l'historique via une **page web** servie par un **point d'acces Wi-Fi**
embarque sur le Raspberry Pi.

## Materiel

| Capteur                      | Reference        | Interface | Pin Pi (BCM)         |
|------------------------------|------------------|-----------|----------------------|
| Anemometre + girouette       | Ultimeter Pro    | 2x reed   | GPIO 17 + 27         |
| GNSS (position + heure)      | u-blox CAM-M8    | UART      | /dev/serial0         |
| Temperature + humidite       | Sensirion SHT30  | I2C       | 0x44 (bus 1)         |
| Pluviometre a auget          | PRONAMIC 9602    | reed      | GPIO 22              |

Schemas detailles : [docs/WIRING.md](docs/WIRING.md).

## Architecture logicielle

6 taches concurrentes, synchronisation par locks fins. Voir
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) pour les diagrammes par tache.

## Installation

### 1. Prerequis systeme

```bash
sudo apt update
sudo apt install -y python3 python3-pip python3-flask python3-smbus i2c-tools

# Activer I2C et UART
sudo raspi-config
#   Interface Options -> I2C    -> Enable
#   Interface Options -> Serial -> Login shell : NO, hardware : YES
```

### 2. Dependances Python

```bash
pip3 install -r requirements.txt
```

### 3. Verification du materiel

```bash
sudo i2cdetect -y 1                # doit lister 44 (SHT30)
cat /dev/serial0                    # doit montrer des trames $GxRMC, $GxGGA
```

### 4. Tests des capteurs (un par un)

Depuis la racine du projet :

```bash
python3 -m tests.test_sht30
python3 -m tests.test_gnss
python3 -m tests.test_wind
python3 -m tests.test_rain
```

### 5. Lancement de la station complete

```bash
sudo mkdir -p /var/lib/weather && sudo chown $USER /var/lib/weather
python3 main.py
# Ouvrir http://<ip-du-pi>:8080
```

### 6. Mode point d'acces Wi-Fi (optionnel)

```bash
cd scripts/
sudo ./setup_wifi_ap.sh
sudo reboot
# Apres redemarrage, se connecter au SSID 'meteo-station' (mdp: meteo1234)
# et ouvrir http://192.168.4.1:8080
```

### 7. Demarrage automatique au boot

```bash
sudo ./scripts/install_service.sh /home/pi/weather_station
sudo journalctl -u weather-station.service -f
```

## API HTTP

| Methode | Route                  | Description                                    |
|---------|------------------------|------------------------------------------------|
| GET     | `/`                    | Tableau de bord HTML (auto-refresh 2s)         |
| GET     | `/history`             | Graphiques de l'historique                     |
| GET     | `/api/current`         | JSON dernier snapshot                          |
| GET     | `/api/history?hours=N` | JSON serie temporelle (N <= 720 h, soit 30 j) |

## Structure du depot

```
weather_station/
|-- main.py                  # orchestrateur
|-- config.py                # constantes hardware/logiciel
|-- sensors/                 # 4 modules capteurs
|   |-- wind.py
|   |-- gnss.py
|   |-- sht30.py
|   `-- rain.py
|-- storage/database.py      # persistance SQLite
|-- web/                     # serveur Flask + templates
|-- tests/                   # 4 scripts de test
|-- scripts/                 # setup Wi-Fi AP + service systemd
`-- docs/                    # ARCHITECTURE.md + WIRING.md
```
