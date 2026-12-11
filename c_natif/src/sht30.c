/*
 * sht30.c - Acces I2C bas niveau via ioctl(I2C_SLAVE) + read/write.
 *
 * Sequence single-shot, repeatabilite haute, sans clock-stretching :
 *   1) ecrire 0x24 0x00
 *   2) sleep 20 ms
 *   3) lire 6 octets : T_msb T_lsb T_crc  H_msb H_lsb H_crc
 *   4) verifier CRC-8 (poly 0x31, init 0xFF) sur chacun des deux groupes
 *   5) T  = -45 + 175 * raw / 65535
 *      RH = 100 * raw / 65535
 */

#define _POSIX_C_SOURCE 200809L

#include "sht30.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <pthread.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>

struct sht30_sensor {
    char            *device;
    int              address;
    double           period_s;
    int              fd;
    pthread_t        thread;
    pthread_mutex_t  mutex;
    atomic_bool      running;
    struct sht30_data data;
};

/* --------------------------------------------------------------------- */
unsigned char sht30_crc8(const unsigned char *data, int len)
{
    unsigned char crc = 0xFF;
    for (int i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x80) ? (unsigned char)((crc << 1) ^ 0x31)
                               : (unsigned char)(crc << 1);
    }
    return crc;
}

/* --------------------------------------------------------------------- */
static int sht30_read_once(struct sht30_sensor *s, double *t, double *h)
{
    /* 1) Commande de mesure */
    unsigned char cmd[2] = { 0x24, 0x00 };
    if (write(s->fd, cmd, 2) != 2) return -1;

    /* 2) Attente conversion (Tmax = 15 ms en haute repeatabilite) */
    struct timespec ts = { 0, 20 * 1000 * 1000 };
    nanosleep(&ts, NULL);

    /* 3) Lecture */
    unsigned char d[6];
    ssize_t n = read(s->fd, d, sizeof(d));
    if (n != 6) return -2;

    /* 4) CRC */
    if (sht30_crc8(d + 0, 2) != d[2]) return -3;
    if (sht30_crc8(d + 3, 2) != d[5]) return -4;

    /* 5) Conversion */
    uint16_t t_raw = ((uint16_t)d[0] << 8) | d[1];
    uint16_t h_raw = ((uint16_t)d[3] << 8) | d[4];
    *t = -45.0 + 175.0 * (t_raw / 65535.0);
    *h = 100.0 * (h_raw / 65535.0);
    if (*h < 0.0)   *h = 0.0;
    if (*h > 100.0) *h = 100.0;
    return 0;
}

/* --------------------------------------------------------------------- */
static void *sht30_thread(void *arg)
{
    struct sht30_sensor *s = (struct sht30_sensor *)arg;

    while (atomic_load(&s->running)) {
        double t, h;
        int rc = sht30_read_once(s, &t, &h);
        if (rc == 0) {
            pthread_mutex_lock(&s->mutex);
            s->data.valid         = true;
            s->data.temperature_c = t;
            s->data.humidity_pct  = h;
            pthread_mutex_unlock(&s->mutex);
        } else {
            fprintf(stderr, "sht30: read failed (%d)\n", rc);
        }

        /* Sommeil interruptible : on decoupe en increments de 100 ms */
        long total_us = (long)(s->period_s * 1e6);
        long step_us  = 100000;
        for (long left = total_us; left > 0 && atomic_load(&s->running);
             left -= step_us) {
            usleep(left < step_us ? left : step_us);
        }
    }
    return NULL;
}

/* --------------------------------------------------------------------- */
struct sht30_sensor *sht30_create(const char *i2c_dev, int address, double period_s)
{
    struct sht30_sensor *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->device   = strdup(i2c_dev ? i2c_dev : I2C_DEVICE);
    s->address  = address ? address : SHT30_ADDR;
    s->period_s = (period_s > 0.0) ? period_s : SHT30_PERIOD_S;
    s->fd       = -1;
    pthread_mutex_init(&s->mutex, NULL);
    atomic_init(&s->running, false);
    return s;
}

int sht30_start(struct sht30_sensor *s)
{
    s->fd = open(s->device, O_RDWR);
    if (s->fd < 0) {
        fprintf(stderr, "sht30: cannot open %s : %s\n",
                s->device, strerror(errno));
        return -1;
    }
    if (ioctl(s->fd, I2C_SLAVE, s->address) < 0) {
        fprintf(stderr, "sht30: ioctl I2C_SLAVE 0x%02x : %s\n",
                s->address, strerror(errno));
        close(s->fd); s->fd = -1;
        return -1;
    }
    atomic_store(&s->running, true);
    if (pthread_create(&s->thread, NULL, sht30_thread, s) != 0) {
        atomic_store(&s->running, false);
        close(s->fd); s->fd = -1;
        return -1;
    }
    return 0;
}

void sht30_stop(struct sht30_sensor *s)
{
    if (!atomic_exchange(&s->running, false)) return;
    pthread_join(s->thread, NULL);
}

void sht30_get_data(struct sht30_sensor *s, struct sht30_data *out)
{
    pthread_mutex_lock(&s->mutex);
    *out = s->data;
    pthread_mutex_unlock(&s->mutex);
}

void sht30_destroy(struct sht30_sensor *s)
{
    if (!s) return;
    sht30_stop(s);
    if (s->fd >= 0) close(s->fd);
    free(s->device);
    pthread_mutex_destroy(&s->mutex);
    free(s);
}
