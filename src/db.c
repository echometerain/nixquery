#include "db.h"

#include <leveldb/c.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "str.h"

enum { WAIT_STEP_MS = 50, WAIT_STEPS = 40 }; /* 2 seconds */

struct Db {
  leveldb_t *handle;
  leveldb_writebatch_t *batch; /* what db_put has collected */
};

static bool exists(const char *folder, const char *suffix) {
  char *path = str_format("%s%s", folder, suffix);
  struct stat info;
  bool found = stat(path, &info) == 0;
  free(path);
  return found;
}

/* Frees LevelDB's error message. It reports a held lock only as text. */
static DbStatus status_of(char *error) {
  if (!error) return DB_OK;
  DbStatus status = strstr(error, "/LOCK: ") ? DB_BUSY : DB_BROKEN;
  leveldb_free(error);
  return status;
}

static DbStatus open_once(Db **db, const char *folder, bool create) {
  /* LevelDB would create the folder even when told not to create a database. */
  if (!create && !exists(folder, "/CURRENT")) return DB_MISSING;
  leveldb_options_t *options = leveldb_options_create();
  leveldb_options_set_create_if_missing(options, create);
  char *error = NULL;
  leveldb_t *handle = leveldb_open(options, folder, &error);
  leveldb_options_destroy(options);
  if (error) return status_of(error);
  *db = mem_resize(NULL, 1, sizeof **db);
  **db = (Db){.handle = handle, .batch = leveldb_writebatch_create()};
  return DB_OK;
}

DbStatus db_open(Db **db, const char *folder) {
  DbStatus status = open_once(db, folder, false);
  for (int i = 0; i < WAIT_STEPS; i++) {
    /* db_replace leaves the folder missing for a moment. */
    bool swapping = status == DB_MISSING && exists(folder, ".old");
    if (status != DB_BUSY && !swapping) break;
    nanosleep(&(struct timespec){.tv_nsec = WAIT_STEP_MS * 1000000L}, NULL);
    status = open_once(db, folder, false);
  }
  return status;
}

static DbStatus destroy(const char *folder) {
  leveldb_options_t *options = leveldb_options_create();
  char *error = NULL;
  leveldb_destroy_db(options, folder, &error);
  leveldb_options_destroy(options);
  return status_of(error);
}

DbStatus db_create(Db **db, const char *folder) {
  DbStatus status = destroy(folder);
  return status == DB_OK ? open_once(db, folder, true) : status;
}

char *db_get(Db *db, const char *key) {
  leveldb_readoptions_t *options = leveldb_readoptions_create();
  char *error = NULL;
  size_t length = 0;
  char *found = leveldb_get(db->handle, options, key, strlen(key), &length, &error);
  leveldb_readoptions_destroy(options);
  if (error) leveldb_free(error);
  if (!found) return NULL;
  char *value = str_format("%.*s", (int)length, found);
  leveldb_free(found);
  return value;
}

void db_put(Db *db, const char *key, const char *value) {
  leveldb_writebatch_put(db->batch, key, strlen(key), value, strlen(value));
}

bool db_commit(Db *db) {
  leveldb_writeoptions_t *options = leveldb_writeoptions_create();
  char *error = NULL;
  leveldb_write(db->handle, options, db->batch, &error);
  leveldb_writeoptions_destroy(options);
  leveldb_writebatch_clear(db->batch);
  if (status_of(error) != DB_OK) return false;
  /* Sort the data into its final files now, not when it is next opened. */
  leveldb_compact_range(db->handle, NULL, 0, NULL, 0);
  return true;
}

void db_each(Db *db, const char *prefix, DbVisit visit, void *context) {
  leveldb_readoptions_t *options = leveldb_readoptions_create();
  leveldb_iterator_t *it = leveldb_create_iterator(db->handle, options);
  size_t prefix_length = strlen(prefix);
  char *text = NULL; /* "key\0value\0", reused for each entry */
  size_t capacity = 0;
  for (leveldb_iter_seek(it, prefix, prefix_length); leveldb_iter_valid(it); leveldb_iter_next(it)) {
    size_t key_length, value_length;
    const char *key = leveldb_iter_key(it, &key_length);
    if (key_length < prefix_length || memcmp(key, prefix, prefix_length) != 0) break;
    const char *value = leveldb_iter_value(it, &value_length);
    if (key_length + value_length + 2 > capacity) {
      capacity = 2 * (key_length + value_length + 2);
      text = mem_resize(text, capacity, 1);
    }
    char *value_copy = text + key_length + 1;
    memcpy(text, key, key_length);
    text[key_length] = '\0';
    memcpy(value_copy, value, value_length);
    value_copy[value_length] = '\0';
    visit(text, value_copy, context);
  }
  free(text);
  leveldb_iter_destroy(it);
  leveldb_readoptions_destroy(options);
}

void db_close(Db *db) {
  if (!db) return;
  leveldb_writebatch_destroy(db->batch);
  leveldb_close(db->handle);
  free(db);
}

DbStatus db_replace(const char *new_folder, const char *folder) {
  char *old_folder = str_format("%s.old", folder);
  /* Holding the current database keeps readers out while it is moved. */
  Db *current = NULL;
  DbStatus status = db_open(&current, folder);
  if (status != DB_BUSY) {
    destroy(old_folder);
    bool moved = !exists(folder, "") || rename(folder, old_folder) == 0;
    status = moved && rename(new_folder, folder) == 0 ? DB_OK : DB_BROKEN;
    db_close(current);
    if (status == DB_OK) destroy(old_folder);
  }
  free(old_folder);
  return status;
}
