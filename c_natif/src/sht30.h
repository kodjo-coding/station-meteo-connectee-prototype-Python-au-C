/* sht30.h - Capteur Sensirion SHT30 (T + RH) */
#ifndef WS_SHT30_H
#define WS_SHT30_H

#include <stdbool.h>

struct sht30_sensor;

struct sht30_data {
    bool   valid;            /* false tant qu'aucune mesure validee */
    double temperature_c;
    double humidity_pct;
};

struct sht30_sensor *sht30_create(const char *i2c_dev, int address, double period_s);
int  sht30_start  (struct sht30_sensor *s);
void sht30_stop   (struct sht30_sensor *s);
void sht30_get_data(struct sht30_sensor *s, struct sht30_data *out);
void sht30_destroy(struct sht30_sensor *s);

/* Helper expose pour les tests */
unsigned char sht30_crc8(const unsigned char *data, int len);

#endif
