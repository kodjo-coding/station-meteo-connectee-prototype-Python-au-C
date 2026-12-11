/*
 * wind.c - Lecture concurrente vitesse + direction (ULTIMETER Pro).
 *
 * Algorithme (datasheet sec. 5) - identique a la version v1 :
 *   T_ref     : front montant Vitesse
 *   T_dir     : 1er front montant Direction apres T_ref
 *   T_cycle   : front montant Vitesse suivant
 *   Vitesse  (km/h) = 1.609 / (T_cycle - T_ref)
 *   Direction (deg) = ((T_dir - T_ref) / (T_cycle - T_ref)) * 360
 *
 * Implementation libgpiod v2 :
 *   - Une seule requete couvre les deux lignes (speed + dir), toutes deux
 *     en INPUT, edge=RISING, bias=PULL_UP. Un seul fd a monitorer.
 *   - Le thread poll() sur le fd de la requete, draine le edge_event_buffer
 *     puis demultiplexe sur l'offset porte par chaque evenement.
 */

#include "wind.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
#include <time.h>
#include <poll.h>
#include <errno.h>
#include <gpiod.h>

#define WIND_EVENT_BUFFER_SIZE 16

struct wind_sensor {
    unsigned int                     speed_offset;
    unsigned int                     dir_offset;

    struct gpiod_chip               *chip;
    struct gpiod_line_request       *request;
    struct gpiod_edge_event_buffer  *event_buffer;

    pthread_t                        thread;
    pthread_mutex_t                  mutex;
    atomic_bool                      running;

    /* Etat publie (protege par mutex) */
    double                           speed_kmh;
    double                           direction_deg;
    double                           last_period_s;

    /* Etat interne de la machine */
    double                           t_ref;
    double                           t_dir;
    bool                             has_t_ref;
    bool                             has_t_dir;
};

/* --------------------------------------------------------------------- */
static double monotonic_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* --------------------------------------------------------------------- */
static void on_speed_edge(struct wind_sensor *w, double now)
{
    pthread_mutex_lock(&w->mutex);
    if (w->has_t_ref) {
        double period = now - w->t_ref;
        if (period > WIND_MIN_PERIOD_S && period < WIND_TIMEOUT_S) {
            w->speed_kmh     = WIND_KMH_PER_HZ / period;
            w->last_period_s = period;
            if (w->has_t_dir && w->t_dir > w->t_ref) {
                double ratio = (w->t_dir - w->t_ref) / period;
                if (ratio >= 0.0 && ratio <= 1.0) {
                    double angle = ratio * 360.0;
                    while (angle >= 360.0) angle -= 360.0;
                    while (angle <    0.0) angle += 360.0;
                    w->direction_deg = angle;
                }
            }
        }
    }
    w->t_ref     = now;
    w->has_t_ref = true;
    w->has_t_dir = false;
    pthread_mutex_unlock(&w->mutex);
}

static void on_dir_edge(struct wind_sensor *w, double now)
{
    pthread_mutex_lock(&w->mutex);
    if (w->has_t_ref && !w->has_t_dir) {
        w->t_dir     = now;
        w->has_t_dir = true;
    }
    pthread_mutex_unlock(&w->mutex);
}

/* Watchdog "vent calme" : si pas d'evenement depuis WIND_TIMEOUT_S */
static void check_timeout(struct wind_sensor *w)
{
    double now = monotonic_seconds();
    pthread_mutex_lock(&w->mutex);
    if (w->has_t_ref && (now - w->t_ref > WIND_TIMEOUT_S)) {
        w->speed_kmh = 0.0;
    }
    pthread_mutex_unlock(&w->mutex);
}

/* --------------------------------------------------------------------- */
static void *wind_thread(void *arg)
{
    struct wind_sensor *w = (struct wind_sensor *)arg;

    int fd = gpiod_line_request_get_fd(w->request);
    struct pollfd pfd = { .fd = fd, .events = POLLIN };

    while (atomic_load(&w->running)) {
        int ret = poll(&pfd, 1, 1000);   /* timeout 1 s -> watchdog */
        if (ret < 0) {
            if (errno == EINTR) continue;
            perror("wind poll");
            break;
        }
        if (ret == 0) {
            check_timeout(w);
            continue;
        }
        if (!(pfd.revents & POLLIN)) continue;

        int n = gpiod_line_request_read_edge_events(
            w->request, w->event_buffer, WIND_EVENT_BUFFER_SIZE);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("wind read_edge_events");
            continue;
        }

        /* Timestamp unique pour ce lot, comme dans la version v1 ou
           'now' etait capture une fois apres poll() pour les deux fd. */
        double now = monotonic_seconds();

        for (int i = 0; i < n; ++i) {
            struct gpiod_edge_event *ev =
                gpiod_edge_event_buffer_get_event(w->event_buffer, (size_t)i);
            if (!ev) continue;

            unsigned int off = gpiod_edge_event_get_line_offset(ev);
            if      (off == w->speed_offset) on_speed_edge(w, now);
            else if (off == w->dir_offset)   on_dir_edge  (w, now);
        }
    }
    return NULL;
}

/* --------------------------------------------------------------------- */
static int build_request(struct wind_sensor *w)
{
    int rc = -1;
    struct gpiod_line_settings   *settings = NULL;
    struct gpiod_line_config     *line_cfg = NULL;
    struct gpiod_request_config  *req_cfg  = NULL;

    settings = gpiod_line_settings_new();
    if (!settings) {
        fprintf(stderr, "wind: gpiod_line_settings_new : %s\n", strerror(errno));
        goto out;
    }
    gpiod_line_settings_set_direction      (settings, GPIOD_LINE_DIRECTION_INPUT);
    gpiod_line_settings_set_edge_detection (settings, GPIOD_LINE_EDGE_RISING);
    gpiod_line_settings_set_bias           (settings, GPIOD_LINE_BIAS_PULL_UP);

    line_cfg = gpiod_line_config_new();
    if (!line_cfg) {
        fprintf(stderr, "wind: gpiod_line_config_new : %s\n", strerror(errno));
        goto out;
    }
    const unsigned int offsets[2] = { w->speed_offset, w->dir_offset };
    if (gpiod_line_config_add_line_settings(line_cfg, offsets, 2, settings) < 0) {
        fprintf(stderr, "wind: gpiod_line_config_add_line_settings : %s\n",
                strerror(errno));
        goto out;
    }

    req_cfg = gpiod_request_config_new();
    if (!req_cfg) {
        fprintf(stderr, "wind: gpiod_request_config_new : %s\n", strerror(errno));
        goto out;
    }
    gpiod_request_config_set_consumer(req_cfg, GPIO_CONSUMER);

    w->request = gpiod_chip_request_lines(w->chip, req_cfg, line_cfg);
    if (!w->request) {
        fprintf(stderr, "wind: gpiod_chip_request_lines : %s\n", strerror(errno));
        goto out;
    }

    w->event_buffer = gpiod_edge_event_buffer_new(WIND_EVENT_BUFFER_SIZE);
    if (!w->event_buffer) {
        fprintf(stderr, "wind: gpiod_edge_event_buffer_new : %s\n", strerror(errno));
        gpiod_line_request_release(w->request);
        w->request = NULL;
        goto out;
    }
    rc = 0;
out:
    if (settings) gpiod_line_settings_free(settings);
    if (line_cfg) gpiod_line_config_free (line_cfg);
    if (req_cfg)  gpiod_request_config_free(req_cfg);
    return rc;
}

/* --------------------------------------------------------------------- */
struct wind_sensor *wind_create(int speed_gpio, int dir_gpio)
{
    struct wind_sensor *w = calloc(1, sizeof(*w));
    if (!w) return NULL;

    w->speed_offset = (unsigned int)speed_gpio;
    w->dir_offset   = (unsigned int)dir_gpio;
    pthread_mutex_init(&w->mutex, NULL);
    atomic_init(&w->running, false);

    w->chip = gpiod_chip_open(GPIO_CHIP_PATH);
    if (!w->chip) {
        fprintf(stderr, "wind: cannot open %s : %s\n",
                GPIO_CHIP_PATH, strerror(errno));
        goto fail;
    }
    if (build_request(w) < 0) goto fail;
    return w;

fail:
    wind_destroy(w);
    return NULL;
}

int wind_start(struct wind_sensor *w)
{
    atomic_store(&w->running, true);
    int rc = pthread_create(&w->thread, NULL, wind_thread, w);
    if (rc != 0) atomic_store(&w->running, false);
    return rc;
}

void wind_stop(struct wind_sensor *w)
{
    if (!atomic_exchange(&w->running, false)) return;
    pthread_join(w->thread, NULL);
}

void wind_get_data(struct wind_sensor *w, struct wind_data *out)
{
    pthread_mutex_lock(&w->mutex);
    out->speed_kmh     = w->speed_kmh;
    out->direction_deg = w->direction_deg;
    out->last_period_s = w->last_period_s;
    pthread_mutex_unlock(&w->mutex);
}

void wind_destroy(struct wind_sensor *w)
{
    if (!w) return;
    wind_stop(w);
    if (w->event_buffer) gpiod_edge_event_buffer_free(w->event_buffer);
    if (w->request)      gpiod_line_request_release  (w->request);
    if (w->chip)         gpiod_chip_close            (w->chip);
    pthread_mutex_destroy(&w->mutex);
    free(w);
}