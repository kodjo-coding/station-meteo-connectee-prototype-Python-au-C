/* wind.h - Anemometre + girouette ULTIMETER Pro */
#ifndef WS_WIND_H
#define WS_WIND_H

struct wind_sensor;

struct wind_data {
    double speed_kmh;
    double direction_deg;
    double last_period_s;   /* diagnostic */
};

struct wind_sensor *wind_create(int speed_gpio, int dir_gpio);
int  wind_start  (struct wind_sensor *w);
void wind_stop   (struct wind_sensor *w);
void wind_get_data(struct wind_sensor *w, struct wind_data *out);
void wind_destroy(struct wind_sensor *w);

#endif
