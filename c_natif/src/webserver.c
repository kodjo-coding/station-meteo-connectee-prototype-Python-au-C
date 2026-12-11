/*
 * webserver.c - HTTP via libmicrohttpd, JSON construit a la main.
 *
 * Le snapshot JSON expose les valeurs brutes + des champs preformates
 * (date_utc_fmt, time_utc_fmt, hdop_quality) pour que la page web n'ait
 * plus qu'a les afficher.
 */

#define _POSIX_C_SOURCE 200809L

#include "webserver.h"
#include "gnss.h"                 /* helpers de formatage */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <microhttpd.h>

#if MHD_VERSION < 0x00097002
typedef int MHD_Result_t;
#else
typedef enum MHD_Result MHD_Result_t;
#endif

struct ws_webserver {
    struct MHD_Daemon       *daemon;
    char                    *web_root;
    struct state_aggregator *state;
    struct ws_database      *db;
};

/* ===================================================================== */
/* Helpers reponses                                                      */
/* ===================================================================== */
static MHD_Result_t respond_buffer(struct MHD_Connection *c,
                                   unsigned status,
                                   const char *body, size_t len,
                                   const char *mime)
{
    struct MHD_Response *r =
        MHD_create_response_from_buffer(len, (void *)body, MHD_RESPMEM_MUST_COPY);
    if (!r) return MHD_NO;
    if (mime) MHD_add_response_header(r, "Content-Type", mime);
    MHD_add_response_header(r, "Cache-Control", "no-store");
    MHD_Result_t ret = MHD_queue_response(c, status, r);
    MHD_destroy_response(r);
    return ret;
}

static MHD_Result_t respond_404(struct MHD_Connection *c)
{
    static const char body[] = "404 Not Found";
    return respond_buffer(c, MHD_HTTP_NOT_FOUND, body, sizeof(body) - 1,
                          "text/plain");
}

static MHD_Result_t serve_file(struct MHD_Connection *c,
                               const char *root, const char *rel,
                               const char *mime)
{
    if (strstr(rel, "..")) return respond_404(c);

    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, rel);

    int fd = open(path, O_RDONLY);
    if (fd < 0) return respond_404(c);

    struct stat sb;
    if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode)) {
        close(fd);
        return respond_404(c);
    }
    struct MHD_Response *r =
        MHD_create_response_from_fd((size_t)sb.st_size, fd);
    if (!r) { close(fd); return MHD_NO; }
    if (mime) MHD_add_response_header(r, "Content-Type", mime);
    MHD_add_response_header(r, "Cache-Control", "no-store");
    MHD_Result_t ret = MHD_queue_response(c, MHD_HTTP_OK, r);
    MHD_destroy_response(r);
    return ret;
}

/* ===================================================================== */
/* Construction JSON snapshot                                            */
/* ===================================================================== */
static int json_real(char *buf, size_t cap, int off, const char *key,
                     double v, int valid, int prec)
{
    if (off < 0 || (size_t)off >= cap) return off;
    int n;
    if (valid) n = snprintf(buf + off, cap - off, "\"%s\":%.*f,", key, prec, v);
    else       n = snprintf(buf + off, cap - off, "\"%s\":null,", key);
    return (n < 0) ? off : off + n;
}

static int json_int(char *buf, size_t cap, int off, const char *key, long v)
{
    if (off < 0 || (size_t)off >= cap) return off;
    int n = snprintf(buf + off, cap - off, "\"%s\":%ld,", key, v);
    return (n < 0) ? off : off + n;
}

static int json_str(char *buf, size_t cap, int off, const char *key,
                    const char *v)
{
    if (off < 0 || (size_t)off >= cap) return off;
    int n = (v && *v)
        ? snprintf(buf + off, cap - off, "\"%s\":\"%s\",", key, v)
        : snprintf(buf + off, cap - off, "\"%s\":null,",   key);
    return (n < 0) ? off : off + n;
}

static int snapshot_to_json(const struct ws_snapshot *s,
                            char *buf, size_t cap)
{
    int o = 0;
    int n = snprintf(buf, cap, "{");
    if (n < 0) return -1;
    o += n;

    o = json_real(buf, cap, o, "timestamp",          s->timestamp_unix,     1, 3);
    o = json_real(buf, cap, o, "temperature_c",      s->temperature_c,      s->has_temp, 2);
    o = json_real(buf, cap, o, "humidity_pct",       s->humidity_pct,       s->has_temp, 1);
    o = json_real(buf, cap, o, "wind_speed_kmh",     s->wind_speed_kmh,     1, 2);
    o = json_real(buf, cap, o, "wind_direction_deg", s->wind_direction_deg, 1, 1);
    o = json_real(buf, cap, o, "rain_mm_total",      s->rain_mm_total,      1, 2);
    o = json_real(buf, cap, o, "rain_rate_mmh",      s->rain_rate_mmh,      1, 2);
    o = json_real(buf, cap, o, "latitude",           s->latitude,           s->has_position, 6);
    o = json_real(buf, cap, o, "longitude",          s->longitude,          s->has_position, 6);
    o = json_real(buf, cap, o, "altitude_m",         s->altitude_m,         s->has_position, 1);
    o = json_int (buf, cap, o, "fix_quality",        s->fix_quality);
    o = json_int (buf, cap, o, "num_satellites",     s->num_satellites);
    o = json_real(buf, cap, o, "hdop",               s->hdop,               s->hdop > 0.0, 2);
    o = json_real(buf, cap, o, "gnss_speed_knots",   s->gnss_speed_knots,   1, 3);
    o = json_real(buf, cap, o, "gnss_speed_kmh",     s->gnss_speed_kmh,     1, 3);
    o = json_str (buf, cap, o, "time_utc",           s->time_utc);
    o = json_str (buf, cap, o, "date_utc",           s->date_utc);

    /* Strings preformatees cote serveur pour faciliter l'affichage. */
    char date_fmt[16], time_fmt[16], hdop_q[16];
    gnss_format_date    (s->date_utc, date_fmt, sizeof(date_fmt));
    gnss_format_utc_time(s->time_utc, time_fmt, sizeof(time_fmt));
    gnss_hdop_quality   (s->hdop,     hdop_q,   sizeof(hdop_q));
    o = json_str (buf, cap, o, "date_utc_fmt", date_fmt);
    o = json_str (buf, cap, o, "time_utc_fmt", time_fmt);
    o = json_str (buf, cap, o, "hdop_quality", hdop_q);

    if (o > 0 && buf[o - 1] == ',') --o;
    if ((size_t)o + 1 >= cap) return -1;
    buf[o++] = '}';
    buf[o]   = '\0';
    return o;
}

/* ===================================================================== */
/* Routes                                                                */
/* ===================================================================== */
static MHD_Result_t handle_api_current(struct ws_webserver *ws,
                                       struct MHD_Connection *c)
{
    struct ws_snapshot s;
    state_snapshot(ws->state, &s);
    char buf[1536];
    int n = snapshot_to_json(&s, buf, sizeof(buf));
    if (n < 0) return respond_buffer(c, 500, "{}", 2, "application/json");
    return respond_buffer(c, 200, buf, (size_t)n, "application/json");
}

struct hist_buf {
    char  *data;
    size_t len;
    size_t cap;
    int    first;
};

static int hist_grow(struct hist_buf *h, size_t need)
{
    if (h->len + need + 1 <= h->cap) return 0;
    size_t newcap = h->cap ? h->cap * 2 : 4096;
    while (newcap < h->len + need + 1) newcap *= 2;
    char *p = realloc(h->data, newcap);
    if (!p) return -1;
    h->data = p; h->cap = newcap;
    return 0;
}

static int hist_append(struct hist_buf *h, const char *s, size_t n)
{
    if (hist_grow(h, n) != 0) return -1;
    memcpy(h->data + h->len, s, n);
    h->len += n;
    h->data[h->len] = '\0';
    return 0;
}

static int history_row_cb(const struct ws_snapshot *s, void *ud)
{
    struct hist_buf *h = (struct hist_buf *)ud;
    char obj[1536];
    int n = snapshot_to_json(s, obj, sizeof(obj));
    if (n < 0) return -1;
    if (!h->first && hist_append(h, ",", 1) != 0) return -1;
    h->first = 0;
    return hist_append(h, obj, (size_t)n);
}

static MHD_Result_t handle_api_history(struct ws_webserver *ws,
                                       struct MHD_Connection *c)
{
    const char *qh = MHD_lookup_connection_value(c, MHD_GET_ARGUMENT_KIND, "hours");
    double hours = qh ? strtod(qh, NULL) : 24.0;

    struct hist_buf h = {0};
    h.first = 1;
    if (hist_append(&h, "[", 1) != 0) return MHD_NO;
    int got = db_query_recent(ws->db, hours, 5000, history_row_cb, &h);
    if (got < 0) {
        free(h.data);
        return respond_buffer(c, 500, "[]", 2, "application/json");
    }
    if (hist_append(&h, "]", 1) != 0) { free(h.data); return MHD_NO; }

    MHD_Result_t ret = respond_buffer(c, 200, h.data, h.len, "application/json");
    free(h.data);
    return ret;
}

/* ===================================================================== */
/* Dispatcher                                                            */
/* ===================================================================== */
static MHD_Result_t handler(void *cls, struct MHD_Connection *c,
                            const char *url, const char *method,
                            const char *version,
                            const char *upload_data,
                            size_t *upload_data_size,
                            void **con_cls)
{
    (void)version; (void)upload_data; (void)upload_data_size;
    struct ws_webserver *ws = (struct ws_webserver *)cls;

    static int dummy;
    if (*con_cls == NULL) { *con_cls = &dummy; return MHD_YES; }
    if (strcmp(method, "GET") != 0) return respond_404(c);

    if (strcmp(url, "/")            == 0)
        return serve_file(c, ws->web_root, "index.html",   "text/html; charset=utf-8");
    if (strcmp(url, "/history")     == 0)
        return serve_file(c, ws->web_root, "history.html", "text/html; charset=utf-8");
    if (strcmp(url, "/style.css")   == 0)
        return serve_file(c, ws->web_root, "style.css",    "text/css");
    if (strcmp(url, "/api/current") == 0)
        return handle_api_current(ws, c);
    if (strcmp(url, "/api/history") == 0)
        return handle_api_history(ws, c);

    return respond_404(c);
}

struct ws_webserver *web_start(int port, const char *web_root,
                               struct state_aggregator *st,
                               struct ws_database *db)
{
    struct ws_webserver *ws = calloc(1, sizeof(*ws));
    if (!ws) return NULL;
    ws->web_root = strdup(web_root);
    ws->state    = st;
    ws->db       = db;
    ws->daemon   = MHD_start_daemon(
        MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_THREAD_PER_CONNECTION,
        port, NULL, NULL, &handler, ws,
        MHD_OPTION_CONNECTION_TIMEOUT, (unsigned)15,
        MHD_OPTION_END);
    if (!ws->daemon) {
        fprintf(stderr, "web: MHD_start_daemon failed\n");
        free(ws->web_root);
        free(ws);
        return NULL;
    }
    fprintf(stderr, "web: serveur demarre sur 0.0.0.0:%d (root=%s)\n",
            port, web_root);
    return ws;
}

void web_stop(struct ws_webserver *ws)
{
    if (!ws) return;
    if (ws->daemon) MHD_stop_daemon(ws->daemon);
    free(ws->web_root);
    free(ws);
}