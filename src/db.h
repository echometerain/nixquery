#ifndef DB_H
#define DB_H

#include <stdbool.h>

/* A small wrapper around LevelDB: text keys and text values. Only one process
 * can have a database open at a time. */

typedef struct Db Db;
typedef enum { DB_OK, DB_MISSING, DB_BUSY, DB_BROKEN } DbStatus;
typedef void (*DbVisit)(const char *key, const char *value, void *context);

/* Opens an existing database. Retries while another process has it, up to 2 s. */
DbStatus db_open(Db **db, const char *folder);

/* Creates an empty database, deleting what is there. DB_BUSY if another process
 * has it open. */
DbStatus db_create(Db **db, const char *folder);

char *db_get(Db *db, const char *key); /* NULL if absent; caller frees */
void db_put(Db *db, const char *key, const char *value); /* buffered until db_commit */
bool db_commit(Db *db);

/* Visits the entries whose key starts with prefix, in order. */
void db_each(Db *db, const char *prefix, DbVisit visit, void *context);

void db_close(Db *db);

/* Puts new_folder in the place of folder. Both must be closed. */
DbStatus db_replace(const char *new_folder, const char *folder);

#endif
