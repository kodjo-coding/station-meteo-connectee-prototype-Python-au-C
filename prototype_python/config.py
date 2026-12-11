"""
Configuration centrale de la station meteo.
Toutes les constantes hardware et logicielles sont ici pour faciliter
les ajustements sans toucher au code des taches.
"""

# ---------------------------------------------------------------------------
# GPIO (numerotation BCM)
# ---------------------------------------------------------------------------
GPIO_WIND_SPEED = 17    # Pin 11 - Anemometre, paire Noir/Jaune
GPIO_WIND_DIR   = 27    # Pin 13 - Direction, paire Rouge/Vert
GPIO_RAIN       = 22    # Pin 15 - Pluviometre PRONAMIC 9602 NO

# ---------------------------------------------------------------------------
# Bus I2C
# ---------------------------------------------------------------------------
I2C_BUS         = 1     # /dev/i2c-1 sur Raspberry Pi
SHT30_ADDR      = 0x44

# ---------------------------------------------------------------------------
# UART (CAM-M8 par defaut: 9600 baud, 8N1)
# ---------------------------------------------------------------------------
GNSS_PORT       = "/dev/serial0"
GNSS_BAUDRATE   = 9600

# ---------------------------------------------------------------------------
# Constantes metrologiques
# ---------------------------------------------------------------------------
# Anemometre Ultimeter Pro : 1 Hz = 1.609 km/h (datasheet sec. 4.1)
WIND_KMH_PER_HZ = 1.609
# Bouncetime des contacts reed (datasheet sec. 2 : 3 a 5 ms)
WIND_BOUNCE_MS  = 3
# Au-dela de cette periode entre 2 fronts de vitesse, on considere "vent nul"
WIND_TIMEOUT_S  = 5.0

# Pluviometre : volume d'eau par basculement (a calibrer selon godet livre)
RAIN_MM_PER_TIP = 0.2
# Filtre anti-rebond ; datasheet recommande 200 ms max
RAIN_BOUNCE_MS  = 200

# Periode de polling SHT30 (compromis precision / consommation)
SHT30_PERIOD_S  = 2.0

# ---------------------------------------------------------------------------
# Persistance
# ---------------------------------------------------------------------------
DB_PATH         = "/var/lib/weather/weather.db"
LOG_PERIOD_S    = 60.0   # Insertion en base toutes les 60 s

# ---------------------------------------------------------------------------
# Serveur web
# ---------------------------------------------------------------------------
WEB_HOST        = "0.0.0.0"
WEB_PORT        = 8080   # 80 necessite root ; 8080 sinon
