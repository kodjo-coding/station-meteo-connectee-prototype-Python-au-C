/*
 * rain.c - Pluviometre PRONAMIC PCB 9602 (terminaux NO 3-4).
 *
 * Au repos : ligne tiree a HIGH par la pull-up. Au basculement de l'auget,
 * fermeture brieve du reed -> front DESCENDANT detecte. Filtrage logiciel
 * (RAIN_BOUNCE_S) en complement.
 *
 * Implementation libgpiod v2 :
 *   - Une requete sur une seule ligne, INPUT + edge=FALLING + bias=PULL_UP.
 *   - Lecture des evenements via gpiod_edge_event_buffer.
 */

#include "rain.h"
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

#define RAIN_EVENT_BUFFER_SIZE 8

struct rain_sensor {
    unsigned int                     gpio_offset;
    double                           mm_per_tip;

    struct gpiod_chip               *chip;
    struct gpiod_line_request       *request;
    struct gpiod_edge_event_buffer  *event_buffer;

    pthread_t                        thread;
    pthread_mutex_t                  mutex;
    atomic_bool                      running;

    struct rain_data                 data;
    double                           last_tip_t;
};

/* --------------------------------------------------------------------- */
static double monotonic_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* --------------------------------------------------------------------- */
static void on_tip(struct rain_sensor *r, double now)
{
    pthread_mutex_lock(&r->mutex);
    if (now - r->last_tip_t >= RAIN_BOUNCE_S) {
        r->last_tip_t = now;
        r->data.tips_total  += 1;
        r->data.tips_period += 1;
        r->data.mm_total  = (double)r->data.tips_total  * r->mm_per_tip;
        r->data.mm_period = (double)r->data.tips_period * r->mm_per_tip;
    }
    pthread_mutex_unlock(&r->mutex);
}

/* --------------------------------------------------------------------- */
static void *rain_thread(void *arg)
{
    struct rain_sensor *r = (struct rain_sensor *)arg;
    int fd = gpiod_line_request_get_fd(r->request);
    struct pollfd pfd = { .fd = fd, .events = POLLIN };

    while (atomic_load(&r->running)) {
        int ret = poll(&pfd, 1, 1000);
        if (ret < 0) {
            if (errno == EINTR) continue;
            perror("rain poll");
            break;
        }
        if (ret == 0) continue;
        if (!(pfd.revents & POLLIN)) continue;

        int n = gpiod_line_request_read_edge_events(
            r->request, r->event_buffer, RAIN_EVENT_BUFFER_SIZE);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("rain read_edge_events");
            continue;
        }

        double now = monotonic_seconds();
        for (int i = 0; i < n; ++i) {
            struct gpiod_edge_event *ev =
                gpiod_edge_event_buffer_get_event(r->event_buffer, (size_t)i);
            if (!ev) continue;
            /* Une seule ligne dans la requete : pas besoin de demux */
            on_tip(r, now);
        }
    }
    return NULL;
}

/* --------------------------------------------------------------------- */
static int build_request(struct rain_sensor *r)
{
    int rc = -1;
    struct gpiod_line_settings   *settings = NULL;
    struct gpiod_line_config     *line_cfg = NULL;
    struct gpiod_request_config  *req_cfg  = NULL;

    settings = gpiod_line_settings_new();
    if (!settings) {
        fprintf(stderr, "rain: gpiod_line_settings_new : %s\n", strerror(errno));
        goto out;
    }
    gpiod_line_settings_set_direction      (settings, GPIOD_LINE_DIRECTION_INPUT);
    gpiod_line_settings_set_edge_detection (settings, GPIOD_LINE_EDGE_FALLING);
    gpiod_line_settings_set_bias           (settings, GPIOD_LINE_BIAS_PULL_UP);

    line_cfg = gpiod_line_config_new();
    if (!line_cfg) {
        fprintf(stderr, "rain: gpiod_line_config_new : %s\n", strerror(errno));
        goto out;
    }
    const unsigned int offsets[1] = { r->gpio_offset };
    if (gpiod_line_config_add_line_settings(line_cfg, offsets, 1, settings) < 0) {
        fprintf(stderr, "rain: gpiod_line_config_add_line_settings : %s\n",
                strerror(errno));
        goto out;
    }

    req_cfg = gpiod_request_config_new();
    if (!req_cfg) {
        fprintf(stderr, "rain: gpiod_request_config_new : %s\n", strerror(errno));
        goto out;
    }
    gpiod_request_config_set_consumer(req_cfg, GPIO_CONSUMER);

    r->request = gpiod_chip_request_lines(r->chip, req_cfg, line_cfg);
    if (!r->request) {
        fprintf(stderr, "rain: gpiod_chip_request_lines : %s\n", strerror(errno));
        goto out;
    }

    r->event_buffer = gpiod_edge_event_buffer_new(RAIN_EVENT_BUFFER_SIZE);
    if (!r->event_buffer) {
        fprintf(stderr, "rain: gpiod_edge_event_buffer_new : %s\n", strerror(errno));
        gpiod_line_request_release(r->request);
        r->request = NULL;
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
struct rain_sensor *rain_create(int gpio, double mm_per_tip)
{
    struct rain_sensor *r = calloc(1, sizeof(*r));
    if (!r) return NULL;

    r->gpio_offset = (unsigned int)gpio;
    r->mm_per_tip  = (mm_per_tip > 0.0) ? mm_per_tip : RAIN_MM_PER_TIP;
    pthread_mutex_init(&r->mutex, NULL);
    atomic_init(&r->running, false);

    r->chip = gpiod_chip_open(GPIO_CHIP_PATH);
    if (!r->chip) {
        fprintf(stderr, "rain: cannot open %s : %s\n",
                GPIO_CHIP_PATH, strerror(errno));
        goto fail;
    }
    if (build_request(r) < 0) goto fail;
    return r;

fail:
    rain_destroy(r);
    return NULL;
}

int rain_start(struct rain_sensor *r)
{
    atomic_store(&r->running, true);
    int rc = pthread_create(&r->thread, NULL, rain_thread, r);
    if (rc != 0) atomic_store(&r->running, false);
    return rc;
}

void rain_stop(struct rain_sensor *r)
{
    if (!atomic_exchange(&r->running, false)) return;
    pthread_join(r->thread, NULL);
}

void rain_get_data(struct rain_sensor *r, struct rain_data *out)
{
    pthread_mutex_lock(&r->mutex);
    *out = r->data;
    pthread_mutex_unlock(&r->mutex);
}

uint32_t rain_reset_period(struct rain_sensor *r)
{
    pthread_mutex_lock(&r->mutex);
    uint32_t n = r->data.tips_period;
    r->data.tips_period = 0;
    r->data.mm_period   = 0.0;
    pthread_mutex_unlock(&r->mutex);
    return n;
}

double rain_mm_per_tip(struct rain_sensor *r)
{
    return r->mm_per_tip;
}

void rain_destroy(struct rain_sensor *r)
{
    if (!r) return;
    rain_stop(r);
    if (r->event_buffer) gpiod_edge_event_buffer_free(r->event_buffer);
    if (r->request)      gpiod_line_request_release  (r->request);
    if (r->chip)         gpiod_chip_close            (r->chip);
    pthread_mutex_destroy(&r->mutex);
    free(r);
}