/*
 * main.c - Orchestrateur de la station meteo.
 *
 * Sequence :
 *   1) Cree les 4 capteurs (wind, gnss, sht30, rain) + agregateur d'etat.
 *   2) Demarre les threads des capteurs.
 *   3) Ouvre la base SQLite et demarre le thread Logger (insertion / 60 s).
 *   4) Demarre le serveur HTTP libmicrohttpd (thread interne).
 *   5) Boucle principale en attente de SIGINT/SIGTERM.
 *   6) Arret coordonne et liberation des ressources.
 */

#define _POSIX_C_SOURCE 200809L

#include "config.h"
#include "wind.h"
#include "gnss.h"
#include "sht30.h"
#include "rain.h"
#include "state.h"
#include "database.h"
#include "webserver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) { (void)sig; g_stop = 1; }

/* --------------------------------------------------------------------- */
struct logger_args {
    atomic_bool             *running;
    struct state_aggregator *state;
    struct rain_sensor      *rain;
    struct ws_database      *db;
    double                   period_s;
};

static double monotonic_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void *logger_thread(void *arg)
{
    struct logger_args *a = (struct logger_args *)arg;
    double last_t = monotonic_seconds();

    while (atomic_load(a->running)) {
        /* Sommeil decoupe pour pouvoir s'arreter rapidement */
        long total_us = (long)(a->period_s * 1e6);
        for (long left = total_us; left > 0 && atomic_load(a->running);
             left -= 100000) {
            usleep(left < 100000 ? left : 100000);
        }
        if (!atomic_load(a->running)) break;

        double now = monotonic_seconds();
        double elapsed = now - last_t;
        last_t = now;

        unsigned tips = rain_reset_period(a->rain);
        double rate = (elapsed > 0)
            ? (tips * rain_mm_per_tip(a->rain)) / (elapsed / 3600.0)
            : 0.0;
        state_update_rain_rate(a->state, rate);

        struct ws_snapshot s;
        state_snapshot(a->state, &s);
        if (db_insert(a->db, &s) != 0) {
            fprintf(stderr, "logger: db_insert echoue\n");
        } else {
            fprintf(stderr, "logger: T=%.1f%s RH=%.0f%s V=%.1f km/h Pluie=%.2f mm\n",
                    s.temperature_c, s.has_temp ? "C" : "?",
                    s.humidity_pct,  s.has_temp ? "%" : "?",
                    s.wind_speed_kmh,
                    s.rain_mm_total);
        }
    }
    return NULL;
}

/* --------------------------------------------------------------------- */
int main(void)
{
    /* Signaux : Ctrl-C, kill ; SIGPIPE ignore (sockets web) */
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    fprintf(stderr, "=== Station meteo (C) demarrage ===\n");

    /* --- Capteurs ----------------------------------------------------- */
    struct wind_sensor  *wind = wind_create(GPIO_WIND_SPEED, GPIO_WIND_DIR);
    struct rain_sensor  *rain = rain_create(GPIO_RAIN, RAIN_MM_PER_TIP);
    struct sht30_sensor *sht  = sht30_create(I2C_DEVICE, SHT30_ADDR, SHT30_PERIOD_S);
    struct gnss_reader  *gnss = gnss_create (GNSS_DEVICE);

    if (!wind || !rain || !sht || !gnss) {
        fprintf(stderr, "main: creation des capteurs echouee\n");
        goto cleanup;
    }
    if (wind_start (wind) != 0) { fprintf(stderr,"main: wind_start\n");  goto cleanup; }
    if (rain_start (rain) != 0) { fprintf(stderr,"main: rain_start\n");  goto cleanup; }
    if (sht30_start(sht)  != 0) { fprintf(stderr,"main: sht30_start\n"); goto cleanup; }
    if (gnss_start (gnss) != 0) {
        fprintf(stderr, "main: gnss_start (on continue sans GNSS)\n");
        /* Non bloquant : on autorise l'execution sans GNSS pour faciliter
           le developpement quand l'UART n'est pas active. */
    }

    /* --- Agregateur + base + logger ----------------------------------- */
    struct state_aggregator *state = state_create(wind, gnss, sht, rain);
    struct ws_database      *db    = db_open(DB_PATH);
    if (!state || !db) { fprintf(stderr,"main: state/db\n"); goto cleanup; }

    atomic_bool log_running;
    atomic_init(&log_running, true);
    struct logger_args la = {
        .running = &log_running,
        .state   = state,
        .rain    = rain,
        .db      = db,
        .period_s = LOG_PERIOD_S,
    };
    pthread_t logger_tid;
    if (pthread_create(&logger_tid, NULL, logger_thread, &la) != 0) {
        fprintf(stderr, "main: logger thread\n");
        goto cleanup_state;
    }

    /* --- Serveur web -------------------------------------------------- */
    struct ws_webserver *web = web_start(WEB_PORT, WEB_ROOT, state, db);
    if (!web) {
        fprintf(stderr, "main: webserver start\n");
        atomic_store(&log_running, false);
        pthread_join(logger_tid, NULL);
        goto cleanup_state;
    }

    /* --- Attente d'arret --------------------------------------------- */
    while (!g_stop) sleep(1);

    fprintf(stderr, "=== arret en cours ===\n");
    web_stop(web);
    atomic_store(&log_running, false);
    pthread_join(logger_tid, NULL);

cleanup_state:
    state_destroy(state);
    db_close(db);

cleanup:
    if (gnss) gnss_destroy(gnss);
    if (sht)  sht30_destroy(sht);
    if (rain) rain_destroy(rain);
    if (wind) wind_destroy(wind);

    fprintf(stderr, "=== arret termine ===\n");
    return 0;
}
