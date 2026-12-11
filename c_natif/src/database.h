/* database.h - Persistance SQLite de l'historique meteo */
#ifndef WS_DATABASE_H
#define WS_DATABASE_H

#include "state.h"

struct ws_database;

struct ws_database *db_open(const char *path);
void                db_close(struct ws_database *db);
int                 db_insert(struct ws_database *db,
                              const struct ws_snapshot *s);

/* Callback invoque pour chaque ligne lue. */
typedef int (*db_row_cb)(const struct ws_snapshot *s, void *ud);

/* Itere sur les N dernieres heures (max 30 j), du plus ancien au plus
   recent. Retourne le nombre de lignes traitees, -1 sur erreur. */
int db_query_recent(struct ws_database *db, double hours, int limit,
                    db_row_cb cb, void *ud);

#endif
