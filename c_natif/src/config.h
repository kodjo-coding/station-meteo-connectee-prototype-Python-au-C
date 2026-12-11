/* config.h - Constantes hardware et logicielles */
#ifndef WS_CONFIG_H
#define WS_CONFIG_H

/* GPIO (numerotation BCM, identique a la version Python) */
#define GPIO_CHIP_PATH      "/dev/gpiochip0"   /* libgpiod v2 : chemin complet */
#define GPIO_WIND_SPEED     17
#define GPIO_WIND_DIR       27
#define GPIO_RAIN           22

/* I2C */
#define I2C_DEVICE          "/dev/i2c-1"
#define SHT30_ADDR          0x44

/* UART */
#define GNSS_DEVICE         "/dev/serial0"
#define GNSS_BAUDRATE       B9600

/* Anemometre Ultimeter Pro */
#define WIND_KMH_PER_HZ     1.609
#define WIND_TIMEOUT_S      5.0
#define WIND_MIN_PERIOD_S   0.016    /* anti-rebond logiciel */

/* Pluviometre PRONAMIC */
#define RAIN_MM_PER_TIP     0.2
#define RAIN_BOUNCE_S       0.2

/* SHT30 */
#define SHT30_PERIOD_S      2.0

/* Persistance */
#define DB_PATH             "/var/lib/weather/weather.db"
#define LOG_PERIOD_S        60.0

/* Serveur web */
#define WEB_PORT            8080
#define WEB_ROOT            "./web"

/* Identifiant pour libgpiod (apparait dans `gpioinfo`) */
#define GPIO_CONSUMER       "weather-station"

#endif /* WS_CONFIG_H */