/* webserver.h - Serveur HTTP libmicrohttpd */
#ifndef WS_WEBSERVER_H
#define WS_WEBSERVER_H

#include "state.h"
#include "database.h"

struct ws_webserver;

struct ws_webserver *web_start(int port,
                               const char *web_root,
                               struct state_aggregator *st,
                               struct ws_database *db);
void                 web_stop(struct ws_webserver *ws);

#endif
