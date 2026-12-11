/*
 * gnss.c - Lecteur CAM-M8 sur UART POSIX (termios).
 *
 * Ajouts par rapport a la version initiale :
 *   - extraction du HDOP depuis la trame GGA,
 *   - calcul de la vitesse en km/h (knots * 1.852),
 *   - helpers de formatage (date, heure, qualite HDOP),
 *   - fonction d'affichage normalisee POSITION GNSS.
 */

#define _POSIX_C_SOURCE 200809L

#include "gnss.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <ctype.h>

#define NMEA_LINE_MAX  120
#define KNOTS_TO_KMH   1.852

struct gnss_reader {
    char            *device;
    int              fd;
    pthread_t        thread;
    pthread_mutex_t  mutex;
    atomic_bool      running;
    struct gnss_data data;
};

/* ===================================================================== */
/* Helpers de parsing NMEA                                               */
/* ===================================================================== */

bool nmea_checksum_ok(const char *s)
{
    if (!s || s[0] != '$') return false;
    const char *star = strchr(s, '*');
    if (!star || strlen(star) < 3) return false;

    unsigned int calc = 0;
    for (const char *p = s + 1; p < star; ++p)
        calc ^= (unsigned char)*p;

    char hex[3] = { star[1], star[2], 0 };
    char *end = NULL;
    unsigned long given = strtoul(hex, &end, 16);
    return (end == hex + 2) && (calc == (unsigned int)given);
}

double nmea_to_decimal(const char *coord, char hemi, bool *ok)
{
    if (ok) *ok = false;
    if (!coord || !*coord) return 0.0;
    const char *dot = strchr(coord, '.');
    if (!dot) return 0.0;
    int deg_len = (int)(dot - coord) - 2;
    if (deg_len <= 0) return 0.0;

    char deg_buf[8] = {0};
    if (deg_len >= (int)sizeof(deg_buf)) return 0.0;
    memcpy(deg_buf, coord, deg_len);

    char *e1 = NULL, *e2 = NULL;
    double deg = strtod(deg_buf, &e1);
    double mn  = strtod(coord + deg_len, &e2);
    if (e1 == deg_buf || e2 == coord + deg_len) return 0.0;

    double v = deg + mn / 60.0;
    if (hemi == 'S' || hemi == 'W') v = -v;
    if (ok) *ok = true;
    return v;
}

static int split_fields(char *buf, char *fields[], int max)
{
    int n = 0;
    char *p = buf;
    fields[n++] = p;
    while (*p && n < max) {
        if (*p == ',') {
            *p = '\0';
            fields[n++] = p + 1;
        } else if (*p == '*') {
            *p = '\0';
            break;
        }
        ++p;
    }
    return n;
}

/* ===================================================================== */
/* Helpers de formatage publics                                          */
/* ===================================================================== */

void gnss_format_date(const char *raw, char *out, size_t outlen)
{
    if (!out || outlen == 0) return;
    if (!raw || strlen(raw) != 6) {
        snprintf(out, outlen, "Inconnue");
        return;
    }
    snprintf(out, outlen, "%c%c/%c%c/20%c%c",
             raw[0], raw[1], raw[2], raw[3], raw[4], raw[5]);
}

void gnss_format_utc_time(const char *raw, char *out, size_t outlen)
{
    if (!out || outlen == 0) return;
    if (!raw || strlen(raw) < 6) {
        snprintf(out, outlen, "Inconnue");
        return;
    }
    snprintf(out, outlen, "%c%c:%c%c:%c%c UTC",
             raw[0], raw[1], raw[2], raw[3], raw[4], raw[5]);
}

void gnss_hdop_quality(double hdop, char *out, size_t outlen)
{
    if (!out || outlen == 0) return;
    const char *q;
    if      (hdop <= 0.0) q = "Inconnue";
    else if (hdop <  1.0) q = "Excellente";
    else if (hdop <  2.0) q = "Très bonne";
    else if (hdop <  5.0) q = "Bonne";
    else if (hdop < 10.0) q = "Moyenne";
    else                  q = "Faible";
    snprintf(out, outlen, "%s", q);
}

/* ===================================================================== */
/* Affichage normalise POSITION GNSS                                     */
/* ===================================================================== */

void gnss_print_position(const struct gnss_data *d)
{
    char date_fmt[16];
    char time_fmt[16];
    char hdop_q  [16];
    gnss_format_date    (d->date,     date_fmt, sizeof(date_fmt));
    gnss_format_utc_time(d->time_utc, time_fmt, sizeof(time_fmt));
    gnss_hdop_quality   (d->hdop,     hdop_q,   sizeof(hdop_q));

    printf("\nPOSITION GNSS\n");
    printf("Date UTC        : %s\n", date_fmt);
    printf("Heure UTC       : %s\n", time_fmt);

    if (d->has_position) {
        printf("Latitude        : %.6f°\n", d->latitude);
        printf("Longitude       : %.6f°\n", d->longitude);
    } else {
        printf("Latitude        : Inconnue\n");
        printf("Longitude       : Inconnue\n");
    }

    printf("Vitesse         : %.3f nœuds = %.3f km/h\n",
           d->speed_knots, d->speed_kmh);

    if (d->has_position)
        printf("Altitude        : %.1f m\n", d->altitude_m);
    else
        printf("Altitude        : Inconnue\n");

    printf("Satellites      : %02d\n", d->num_satellites);

    if (d->hdop > 0.0)
        printf("Précision HDOP  : %.2f (%s)\n", d->hdop, hdop_q);
    else
        printf("Précision HDOP  : Inconnue\n");
}

/* ===================================================================== */
/* Parsers RMC + GGA                                                     */
/* ===================================================================== */

static void parse_rmc(struct gnss_reader *g, char **f, int n)
{
    /* $xxRMC, time, status, lat, NS, lon, EW, speed, course, date, ... */
    if (n < 10) return;
    if (f[2][0] != 'A') return;

    bool ok_lat, ok_lon;
    double lat = nmea_to_decimal(f[3], f[4][0], &ok_lat);
    double lon = nmea_to_decimal(f[5], f[6][0], &ok_lon);
    if (!ok_lat || !ok_lon) return;
    double speed_kn = (f[7][0]) ? strtod(f[7], NULL) : 0.0;

    pthread_mutex_lock(&g->mutex);
    g->data.has_position = true;
    g->data.latitude     = lat;
    g->data.longitude    = lon;
    g->data.speed_knots  = speed_kn;
    g->data.speed_kmh    = speed_kn * KNOTS_TO_KMH;
    strncpy(g->data.time_utc, f[1], sizeof(g->data.time_utc) - 1);
    strncpy(g->data.date,     f[9], sizeof(g->data.date)     - 1);
    g->data.time_utc[sizeof(g->data.time_utc)-1] = '\0';
    g->data.date    [sizeof(g->data.date)    -1] = '\0';
    pthread_mutex_unlock(&g->mutex);
}

static void parse_gga(struct gnss_reader *g, char **f, int n)
{
    /* $xxGGA, time, lat, NS, lon, EW, fix, sats, hdop, alt, M, ... */
    if (n < 10) return;
    int    fix  = (f[6][0]) ? atoi(f[6])       : 0;
    int    sats = (f[7][0]) ? atoi(f[7])       : 0;
    double hdop = (f[8][0]) ? strtod(f[8],NULL): 0.0;
    double alt  = (f[9][0]) ? strtod(f[9],NULL): 0.0;

    pthread_mutex_lock(&g->mutex);
    g->data.fix_quality    = fix;
    g->data.num_satellites = sats;
    if (f[8][0]) g->data.hdop       = hdop;
    if (f[9][0]) g->data.altitude_m = alt;
    pthread_mutex_unlock(&g->mutex);
}

static void process_line(struct gnss_reader *g, const char *line)
{
    if (!nmea_checksum_ok(line)) return;

    char buf[NMEA_LINE_MAX + 1];
    strncpy(buf, line + 1, NMEA_LINE_MAX);
    buf[NMEA_LINE_MAX] = '\0';

    char *fields[24] = {0};
    int n = split_fields(buf, fields, 24);
    if (n < 1) return;

    const char *id = fields[0];
    size_t l = strlen(id);
    if (l < 5) return;
    const char *type = id + l - 3;

    if      (strcmp(type, "RMC") == 0) parse_rmc(g, fields, n);
    else if (strcmp(type, "GGA") == 0) parse_gga(g, fields, n);
}

/* ===================================================================== */
/* Configuration termios + thread                                        */
/* ===================================================================== */

static int configure_uart(int fd)
{
    struct termios tty;
    if (tcgetattr(fd, &tty) != 0) return -1;

    cfsetospeed(&tty, GNSS_BAUDRATE);
    cfsetispeed(&tty, GNSS_BAUDRATE);

    tty.c_cflag &= ~PARENB;
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |=  CS8;
    tty.c_cflag &= ~CRTSCTS;
    tty.c_cflag |=  CLOCAL | CREAD;

    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ECHONL | ISIG);
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);
    tty.c_oflag &= ~OPOST;
    tty.c_oflag &= ~ONLCR;

    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 10;

    return tcsetattr(fd, TCSANOW, &tty);
}

static void *gnss_thread(void *arg)
{
    struct gnss_reader *g = (struct gnss_reader *)arg;
    char line[NMEA_LINE_MAX + 1];
    int  pos = 0;

    while (atomic_load(&g->running)) {
        char c;
        ssize_t r = read(g->fd, &c, 1);
        if (r < 0) {
            if (errno == EINTR) continue;
            usleep(100000);
            continue;
        }
        if (r == 0) continue;

        if (c == '\r') continue;
        if (c == '\n') {
            line[pos] = '\0';
            if (pos > 0) process_line(g, line);
            pos = 0;
            continue;
        }
        if (pos < NMEA_LINE_MAX) {
            line[pos++] = c;
        } else {
            pos = 0;
        }
    }
    return NULL;
}

/* ===================================================================== */
/* API publique                                                          */
/* ===================================================================== */

struct gnss_reader *gnss_create(const char *device)
{
    struct gnss_reader *g = calloc(1, sizeof(*g));
    if (!g) return NULL;
    g->device = strdup(device ? device : GNSS_DEVICE);
    g->fd = -1;
    pthread_mutex_init(&g->mutex, NULL);
    atomic_init(&g->running, false);
    return g;
}

int gnss_start(struct gnss_reader *g)
{
    g->fd = open(g->device, O_RDONLY | O_NOCTTY);
    if (g->fd < 0) {
        fprintf(stderr, "gnss: cannot open %s : %s\n", g->device, strerror(errno));
        return -1;
    }
    if (configure_uart(g->fd) < 0) {
        fprintf(stderr, "gnss: termios config failed : %s\n", strerror(errno));
        close(g->fd); g->fd = -1;
        return -1;
    }
    atomic_store(&g->running, true);
    if (pthread_create(&g->thread, NULL, gnss_thread, g) != 0) {
        atomic_store(&g->running, false);
        close(g->fd); g->fd = -1;
        return -1;
    }
    return 0;
}

void gnss_stop(struct gnss_reader *g)
{
    if (!atomic_exchange(&g->running, false)) return;
    pthread_join(g->thread, NULL);
}

void gnss_get_data(struct gnss_reader *g, struct gnss_data *out)
{
    pthread_mutex_lock(&g->mutex);
    *out = g->data;
    pthread_mutex_unlock(&g->mutex);
}

void gnss_destroy(struct gnss_reader *g)
{
    if (!g) return;
    gnss_stop(g);
    if (g->fd >= 0) close(g->fd);
    free(g->device);
    pthread_mutex_destroy(&g->mutex);
    free(g);
}