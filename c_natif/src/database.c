/*
 * database.c - Wrapper SQLite. Schema etendu pour inclure HDOP et
 * vitesse GNSS (noeuds + km/h). Migration automatique des bases
 * preexistantes via ALTER TABLE tolerant aux "duplicate column".
 */

#define _POSIX_C_SOURCE 200809L

#include "database.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <libgen.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <sqlite3.h>

struct ws_database {
    sqlite3        *db;
    pthread_mutex_t mutex;
    sqlite3_stmt   *insert_stmt;
};

static const char *SCHEMA =
    "CREATE TABLE IF NOT EXISTS measurements ("
    "  id                 INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  timestamp          REAL    NOT NULL,"
    "  temperature_c      REAL,"
    "  humidity_pct       REAL,"
    "  wind_speed_kmh     REAL,"
    "  wind_direction_deg REAL,"
    "  rain_mm_total      REAL,"
    "  rain_rate_mmh      REAL,"
    "  latitude           REAL,"
    "  longitude          REAL,"
    "  altitude_m         REAL,"
    "  fix_quality        INTEGER,"
    "  num_satellites     INTEGER,"
    "  hdop               REAL,"
    "  gnss_speed_knots   REAL,"
    "  gnss_speed_kmh     REAL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_measurements_ts ON measurements(timestamp);";

/* Pour les bases creees avant l'ajout des colonnes GNSS etendues. */
static const char *MIGRATIONS[] = {
    "ALTER TABLE measurements ADD COLUMN hdop             REAL",
    "ALTER TABLE measurements ADD COLUMN gnss_speed_knots REAL",
    "ALTER TABLE measurements ADD COLUMN gnss_speed_kmh   REAL",
    NULL
};

static const char *INSERT_SQL =
    "INSERT INTO measurements ("
    "  timestamp, temperature_c, humidity_pct,"
    "  wind_speed_kmh, wind_direction_deg,"
    "  rain_mm_total, rain_rate_mmh,"
    "  latitude, longitude, altitude_m,"
    "  fix_quality, num_satellites,"
    "  hdop, gnss_speed_knots, gnss_speed_kmh"
    ") VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

/* --------------------------------------------------------------------- */
static int mkdir_p(const char *path)
{
    char buf[512]; strncpy(buf, path, sizeof(buf) - 1); buf[sizeof(buf)-1] = 0;
    char *dir = dirname(buf);
    if (!dir || strcmp(dir, ".") == 0 || strcmp(dir, "/") == 0) return 0;

    char tmp[512]; strncpy(tmp, dir, sizeof(tmp) - 1); tmp[sizeof(tmp)-1] = 0;
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = 0;
            if (mkdir(tmp, 0755) < 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) < 0 && errno != EEXIST) return -1;
    return 0;
}

/* --------------------------------------------------------------------- */
struct ws_database *db_open(const char *path)
{
    if (mkdir_p(path) != 0) {
        fprintf(stderr, "db: mkdir_p(%s) : %s\n", path, strerror(errno));
    }
    struct ws_database *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    pthread_mutex_init(&d->mutex, NULL);

    if (sqlite3_open(path, &d->db) != SQLITE_OK) {
        fprintf(stderr, "db: sqlite3_open(%s) : %s\n",
                path, sqlite3_errmsg(d->db));
        free(d); return NULL;
    }
    char *err = NULL;
    if (sqlite3_exec(d->db, SCHEMA, NULL, NULL, &err) != SQLITE_OK) {
        fprintf(stderr, "db: schema : %s\n", err ? err : "?");
        sqlite3_free(err);
        sqlite3_close(d->db);
        free(d); return NULL;
    }

    /* Migrations douces : on ignore l'erreur "duplicate column name". */
    for (int i = 0; MIGRATIONS[i]; ++i) {
        err = NULL;
        if (sqlite3_exec(d->db, MIGRATIONS[i], NULL, NULL, &err) != SQLITE_OK) {
            if (err && strstr(err, "duplicate column") == NULL) {
                fprintf(stderr, "db: migration %d : %s\n", i, err);
            }
            sqlite3_free(err);
        }
    }

    if (sqlite3_prepare_v2(d->db, INSERT_SQL, -1, &d->insert_stmt, NULL)
        != SQLITE_OK) {
        fprintf(stderr, "db: prepare : %s\n", sqlite3_errmsg(d->db));
        sqlite3_close(d->db); free(d); return NULL;
    }
    return d;
}

void db_close(struct ws_database *d)
{
    if (!d) return;
    if (d->insert_stmt) sqlite3_finalize(d->insert_stmt);
    if (d->db) sqlite3_close(d->db);
    pthread_mutex_destroy(&d->mutex);
    free(d);
}

/* --------------------------------------------------------------------- */
static void bind_real_or_null(sqlite3_stmt *st, int idx, double v, int valid)
{
    if (valid) sqlite3_bind_double(st, idx, v);
    else       sqlite3_bind_null  (st, idx);
}

int db_insert(struct ws_database *d, const struct ws_snapshot *s)
{
    pthread_mutex_lock(&d->mutex);
    sqlite3_reset       (d->insert_stmt);
    sqlite3_clear_bindings(d->insert_stmt);

    sqlite3_bind_double(d->insert_stmt,  1, s->timestamp_unix);
    bind_real_or_null  (d->insert_stmt,  2, s->temperature_c,   s->has_temp);
    bind_real_or_null  (d->insert_stmt,  3, s->humidity_pct,    s->has_temp);
    sqlite3_bind_double(d->insert_stmt,  4, s->wind_speed_kmh);
    sqlite3_bind_double(d->insert_stmt,  5, s->wind_direction_deg);
    sqlite3_bind_double(d->insert_stmt,  6, s->rain_mm_total);
    sqlite3_bind_double(d->insert_stmt,  7, s->rain_rate_mmh);
    bind_real_or_null  (d->insert_stmt,  8, s->latitude,        s->has_position);
    bind_real_or_null  (d->insert_stmt,  9, s->longitude,       s->has_position);
    bind_real_or_null  (d->insert_stmt, 10, s->altitude_m,      s->has_position);
    sqlite3_bind_int   (d->insert_stmt, 11, s->fix_quality);
    sqlite3_bind_int   (d->insert_stmt, 12, s->num_satellites);
    bind_real_or_null  (d->insert_stmt, 13, s->hdop,            s->hdop > 0.0);
    sqlite3_bind_double(d->insert_stmt, 14, s->gnss_speed_knots);
    sqlite3_bind_double(d->insert_stmt, 15, s->gnss_speed_kmh);

    int rc = sqlite3_step(d->insert_stmt);
    pthread_mutex_unlock(&d->mutex);
    return (rc == SQLITE_DONE) ? 0 : -1;
}

/* --------------------------------------------------------------------- */
static double col_double_or_default(sqlite3_stmt *st, int i)
{
    if (sqlite3_column_type(st, i) == SQLITE_NULL) return 0.0;
    return sqlite3_column_double(st, i);
}

int db_query_recent(struct ws_database *d, double hours, int limit,
                    db_row_cb cb, void *ud)
{
    if (hours <= 0)        hours = 24;
    if (hours > 24 * 30)   hours = 24 * 30;
    if (limit <= 0)        limit = 5000;

    double end   = (double)time(NULL);
    double start = end - hours * 3600.0;

    const char *sql =
        "SELECT timestamp, temperature_c, humidity_pct,"
        " wind_speed_kmh, wind_direction_deg,"
        " rain_mm_total, rain_rate_mmh,"
        " latitude, longitude, altitude_m,"
        " fix_quality, num_satellites,"
        " hdop, gnss_speed_knots, gnss_speed_kmh"
        " FROM measurements WHERE timestamp BETWEEN ? AND ?"
        " ORDER BY timestamp ASC LIMIT ?;";

    pthread_mutex_lock(&d->mutex);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->db, sql, -1, &st, NULL) != SQLITE_OK) {
        pthread_mutex_unlock(&d->mutex);
        return -1;
    }
    sqlite3_bind_double(st, 1, start);
    sqlite3_bind_double(st, 2, end);
    sqlite3_bind_int   (st, 3, limit);

    int n = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        struct ws_snapshot s; memset(&s, 0, sizeof(s));
        s.timestamp_unix     = sqlite3_column_double(st, 0);
        s.has_temp           = (sqlite3_column_type(st, 1) != SQLITE_NULL);
        s.temperature_c      = col_double_or_default(st, 1);
        s.humidity_pct       = col_double_or_default(st, 2);
        s.wind_speed_kmh     = col_double_or_default(st, 3);
        s.wind_direction_deg = col_double_or_default(st, 4);
        s.rain_mm_total      = col_double_or_default(st, 5);
        s.rain_rate_mmh      = col_double_or_default(st, 6);
        s.has_position       = (sqlite3_column_type(st, 7) != SQLITE_NULL);
        s.latitude           = col_double_or_default(st, 7);
        s.longitude          = col_double_or_default(st, 8);
        s.altitude_m         = col_double_or_default(st, 9);
        s.fix_quality        = sqlite3_column_int   (st,10);
        s.num_satellites     = sqlite3_column_int   (st,11);
        s.hdop               = col_double_or_default(st,12);
        s.gnss_speed_knots   = col_double_or_default(st,13);
        s.gnss_speed_kmh     = col_double_or_default(st,14);

        if (cb && cb(&s, ud) != 0) break;
        ++n;
    }
    sqlite3_finalize(st);
    pthread_mutex_unlock(&d->mutex);
    return n;
}