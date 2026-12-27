#include "index.h"

#include <stdlib.h>
#include <string.h>

#include "str.h"
#include "ui.h"

char *index_folder(void) {
  char *cache = user_folder("XDG_CACHE_HOME", ".cache");
  char *folder = str_format("%s/nixquery/index", cache);
  free(cache);
  return folder;
}

static bool has_value(Db *db, const char *key, const char *expected) {
  char *value = db_get(db, key);
  bool same = value && strcmp(value, expected) == 0;
  free(value);
  return same;
}

Db *index_open(bool required) {
  char *folder = index_folder();
  Db *db = NULL;
  DbStatus status = db_open(&db, folder);
  free(folder);

  if (status == DB_OK && has_value(db, "meta:format", INDEX_FORMAT)) return db;
  const char *problem = status == DB_MISSING ? "no index yet; run: n$"
                      : status == DB_BUSY    ? "the index is in use by another process; try again"
                      : status == DB_BROKEN  ? "the index cannot be read; run: n$"
                                             : "the index is from another version of nixquery; run: n$";
  if (status == DB_OK) db_close(db);
  if (required) ui_error("%s", problem);
  else if (status != DB_MISSING) ui_warn("%s", problem);
  return NULL;
}

bool index_is_current(Db *db, const Config *config, const char *profiles) {
  return has_value(db, "meta:flake", config->flake) && has_value(db, "meta:nixpkgs", config->nixpkgs) &&
         has_value(db, "meta:profiles", profiles);
}
