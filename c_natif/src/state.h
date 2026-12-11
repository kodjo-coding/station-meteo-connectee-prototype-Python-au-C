/* state.h - Snapshot atomique de tous les capteurs */
#ifndef WS_STATE_H
#define WS_STATE_H

#include <stdbool.h>
#include <pthread.h>

#include "wind.h"
#include "gnss.h"
#include "sht30.h"
#include "rain.h"

struct ws_snapshot {
    double  timestamp_unix;

    /* SHT30 */
    bool    has_temp;
    double  temperature_c;
    double  humidity_pct;

    /* Vent */
    double  wind_speed_kmh;
    double  wind_direction_deg;

    /* Pluie */
    double  rain_mm_total;
    double  rain_rate_mmh;

    /* GNSS */
    bool    has_position;
    double  latitude;
    double  longitude;
    double  altitude_m;
    int     fix_quality;
    int     num_satellites;
    double  hdop;
    double  gnss_speed_knots;
    double  gnss_speed_kmh;
    char    time_utc[12];
    char    date_utc[8];
};

struct state_aggregator;

struct state_aggregator *state_create(struct wind_sensor *w,
                                      struct gnss_reader *g,
                                      struct sht30_sensor *s,
                                      struct rain_sensor *r);
void state_destroy(struct state_aggregator *st);

void   state_update_rain_rate(struct state_aggregator *st, double mmh);
void   state_snapshot         (struct state_aggregator *st,
                               struct ws_snapshot *out);

#endif