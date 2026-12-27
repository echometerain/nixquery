#include "known.h"

#include <stdlib.h>
#include <string.h>

#include "cache.h"

void source_add(StrList *sources, const char *key, const char *input, const char *set) {
  char *source = str_format("%s\t%s\t%s", key, input, set);
  list_add(sources, source);
  free(source);
}

const char *source_find(const StrList *sources, const char *key) {
  size_t length = strlen(key), low = 0, high = sources->count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    const char *source = sources->items[middle];
    int order = strncmp(source, key, length);
    if (order == 0 && source[length] == '\t') return source + length + 1;
    if (order < 0) low = middle + 1;
    else high = middle; /* also for a longer key that starts with this one */
  }
  return NULL;
}

/* The sources in an "origin, mark, input, set, size, pname, version, hidden, store path..." row, which
 * are still right after a change to another profile. */
static void add_package_sources(Known *known, const char *row) {
  char *copy = str_copy(row), *rest = copy, *field[8];
  for (int i = 0; i < 8; i++) field[i] = str_next(&rest, '\t');
  for (const char *path; (path = str_next(&rest, '\t'));) source_add(&known->sources, path, field[2], field[3]);
  free(copy);
}

static void add_row(Known *known, char *row) {
  const char *kind = str_next(&row, '\t');
  if (!row) return;
  if (strcmp(kind, "package") == 0) {
    list_add(&known->packages, row);
    add_package_sources(known, row);
    return;
  }
  if (strcmp(kind, "unused") == 0) {
    list_add(&known->unused, row);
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
  } else if (strcmp(kind, "from") == 0) {
    const char *input = str_next(&row, '\t'), *set = str_next(&row, '\t');
    if (!set) return;
    source_add(&known->sources, first, input, set);
    if (*second) source_add(&known->sources, second, input, set);
  } else if (strcmp(kind, "known") == 0) {
    if (strcmp(first, "system") == 0) known->system = true;
    if (strcmp(first, "home") == 0) known->home = true;
  }
}

Known known_read(char *rows) {
  Known known = {0};
  for (char *row; (row = str_next(&rows, '\n'));) add_row(&known, row);
  list_sort(&known.manual);
  list_sort(&known.sources);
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
  list_free(&known->sources);
  list_free(&known->unused);
  free(known->managed);
  free(known->identity);
}
