/* rain.h - Pluviometre PRONAMIC 9602 (compteur d'augets) */
#ifndef WS_RAIN_H
#define WS_RAIN_H

#include <stdint.h>

struct rain_sensor;

struct rain_data {
    uint64_t tips_total;     /* depuis le demarrage */
    uint32_t tips_period;    /* depuis le dernier reset_period() */
    double   mm_total;
    double   mm_period;
};

struct rain_sensor *rain_create(int gpio, double mm_per_tip);
int      rain_start  (struct rain_sensor *r);
void     rain_stop   (struct rain_sensor *r);
void     rain_get_data(struct rain_sensor *r, struct rain_data *out);
uint32_t rain_reset_period(struct rain_sensor *r);
double   rain_mm_per_tip(struct rain_sensor *r);
void     rain_destroy(struct rain_sensor *r);

#endif
