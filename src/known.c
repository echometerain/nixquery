#include "known.h"

#include <stdlib.h>
#include <string.h>

#include "cache.h"

static void add_row(Known *known, char *row) {
  const char *kind = str_next(&row, '\t');
  if (!row) return;
  if (strcmp(kind, "package") == 0) {
    list_add(&known->packages, row);
    return;
  }
  if (strcmp(kind, "managed") == 0) {
    free(known->managed);
    known->managed = str_copy(row);
    return;
  }
  const char *first = str_next(&row, '\t'), *second = str_next(&row, '\t');
  if (strcmp(kind, "manual") == 0) {
    list_add(&known->manual, first);
    if (second && *second) list_add(&known->manual, second);
  } else if (strcmp(kind, "known") == 0) {
    if (strcmp(first, "system") == 0) known->system = true;
    if (strcmp(first, "home") == 0) known->home = true;
  }
}

Known known_read(char *rows) {
  Known known = {0};
  for (char *row; (row = str_next(&rows, '\n'));) add_row(&known, row);
  list_sort(&known.manual);
  return known;
}

Known known_load(const Config *config) {
  char *key = cache_key(INSTALLED_FILE), *identity = key;
  const char *flake = key ? str_next(&identity, '\t') : NULL;
  /* From the same configuration, the marks are worth using even if the profiles have changed. */
  char *rows = flake && strcmp(flake, config->flake) == 0 ? cache_rows(INSTALLED_FILE) : NULL;
  Known known = known_read(rows);
  if (rows && identity) known.identity = str_copy(identity);
  free(rows);
  free(key);
  return known;
}

void known_free(Known *known) {
  list_free(&known->manual);
  list_free(&known->packages);
  free(known->managed);
  free(known->identity);
}
