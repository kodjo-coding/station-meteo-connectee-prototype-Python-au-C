/* gnss.h - Lecteur u-blox CAM-M8 (UART NMEA) */
#ifndef WS_GNSS_H
#define WS_GNSS_H

#include <stdbool.h>
#include <stddef.h>

struct gnss_reader;

struct gnss_data {
    bool   has_position;        /* true si lat/lon valides */
    double latitude;            /* degres decimaux signes */
    double longitude;
    double altitude_m;
    double speed_knots;
    double speed_kmh;           /* speed_knots * 1.852 */
    int    fix_quality;         /* 0=none, 1=GPS, 2=DGPS, ... */
    int    num_satellites;
    double hdop;                /* Horizontal Dilution Of Precision */
    char   time_utc[12];        /* brut NMEA "hhmmss.ss" ou ""    */
    char   date[8];             /* brut NMEA "ddmmyy"    ou ""    */
};

struct gnss_reader *gnss_create(const char *device);
int  gnss_start   (struct gnss_reader *g);
void gnss_stop    (struct gnss_reader *g);
void gnss_get_data(struct gnss_reader *g, struct gnss_data *out);
void gnss_destroy (struct gnss_reader *g);

/* Helpers exposes (tests unitaires + affichage cote serveur web) */
bool   nmea_checksum_ok(const char *sentence);
double nmea_to_decimal (const char *coord, char hemi, bool *ok);

/* Tailles minimales conseillees pour les buffers de sortie :
 *   format_date     : 11 octets ("DD/MM/YYYY"  + NUL)
 *   format_utc_time : 14 octets ("HH:MM:SS UTC" + NUL)
 *   hdop_quality    : 16 octets (le plus long est "Tres bonne" + NUL)
 */
void gnss_format_date    (const char *raw, char *out, size_t outlen);
void gnss_format_utc_time(const char *raw, char *out, size_t outlen);
void gnss_hdop_quality   (double hdop, char *out, size_t outlen);

/* Affichage console au format normalise du cahier des charges. */
void gnss_print_position (const struct gnss_data *d);

#endif