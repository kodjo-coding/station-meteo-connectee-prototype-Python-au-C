/*
 * state.c - Compose un snapshot coherent depuis les 4 capteurs.
 */

#define _POSIX_C_SOURCE 200809L

#include "state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <sys/time.h>

struct state_aggregator {
    struct wind_sensor  *wind;
    struct gnss_reader  *gnss;
    struct sht30_sensor *sht;
    struct rain_sensor  *rain;
    pthread_mutex_t      mutex;
    double               last_rain_rate_mmh;
};

struct state_aggregator *
state_create(struct wind_sensor *w, struct gnss_reader *g,
             struct sht30_sensor *s, struct rain_sensor *r)
{
    struct state_aggregator *st = calloc(1, sizeof(*st));
    if (!st) return NULL;
    st->wind = w; st->gnss = g; st->sht = s; st->rain = r;
    pthread_mutex_init(&st->mutex, NULL);
    return st;
}

void state_destroy(struct state_aggregator *st)
{
    if (!st) return;
    pthread_mutex_destroy(&st->mutex);
    free(st);
}

void state_update_rain_rate(struct state_aggregator *st, double mmh)
{
    pthread_mutex_lock(&st->mutex);
    st->last_rain_rate_mmh = mmh;
    pthread_mutex_unlock(&st->mutex);
}

static double now_unix(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec + (double)tv.tv_usec / 1e6;
}

void state_snapshot(struct state_aggregator *st, struct ws_snapshot *out)
{
    memset(out, 0, sizeof(*out));
    out->timestamp_unix = now_unix();

    struct wind_data  w; wind_get_data(st->wind,  &w);
    struct gnss_data  g; gnss_get_data(st->gnss,  &g);
    struct sht30_data s; sht30_get_data(st->sht,  &s);
    struct rain_data  r; rain_get_data(st->rain,  &r);

    out->wind_speed_kmh     = w.speed_kmh;
    out->wind_direction_deg = w.direction_deg;

    out->has_temp      = s.valid;
    out->temperature_c = s.temperature_c;
    out->humidity_pct  = s.humidity_pct;

    out->rain_mm_total = r.mm_total;
    pthread_mutex_lock(&st->mutex);
    out->rain_rate_mmh = st->last_rain_rate_mmh;
    pthread_mutex_unlock(&st->mutex);

    out->has_position     = g.has_position;
    out->latitude         = g.latitude;
    out->longitude        = g.longitude;
    out->altitude_m       = g.altitude_m;
    out->fix_quality      = g.fix_quality;
    out->num_satellites   = g.num_satellites;
    out->hdop             = g.hdop;
    out->gnss_speed_knots = g.speed_knots;
    out->gnss_speed_kmh   = g.speed_kmh;
    snprintf(out->time_utc, sizeof(out->time_utc), "%s", g.time_utc);
    snprintf(out->date_utc, sizeof(out->date_utc), "%s", g.date);
}