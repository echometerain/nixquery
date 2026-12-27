#include "packages.h"

#include <stdlib.h>
#include <string.h>

#include "cache.h"

static size_t count_lines(const char *text) {
  size_t count = 0;
  for (; text && (text = strchr(text, '\n')); text++) count++;
  return count;
}

/* Adds an "attribute, pname, version, description" row. */
static void add_entry(PackageList *list, char *row) {
  const char *field[4];
  for (int i = 0; i < 4; i++) {
    const char *next = str_next(&row, '\t');
    field[i] = next ? next : "";
  }
  list->items[list->count++] = (Entry){field[0], field[1], field[2], field[3]};
}

PackageList packages_load(const Config *config) {
  PackageList list = {.text = cache_rows(PACKAGES_FILE)};
  if (!list.text) return list;
  char *key = cache_key(INPUTS_FILE), *rest = key;
  const char *flake = key ? str_next(&rest, '\t') : NULL;
  if (flake && strcmp(flake, config->flake) == 0) list.input_text = cache_rows(INPUTS_FILE);
  free(key);

  size_t lines = count_lines(list.text) + count_lines(list.input_text);
  list.items = mem_resize(NULL, lines + 2, sizeof *list.items);
  rest = list.text;
  for (char *row; (row = str_next(&rest, '\n'));)
    if (*row) add_entry(&list, row);
  list.nixpkgs_count = list.count;
  rest = list.input_text;
  for (char *row; (row = str_next(&rest, '\n'));) {
    const char *kind = str_next(&row, '\t');
    if (row && strcmp(kind, "pkg") == 0) add_entry(&list, row);
    if (!row || strcmp(kind, "path") != 0) continue;
    list_add(&list.input_paths, str_next(&row, '\t'));
    list_add(&list.input_attributes, row ? row : "");
  }
  return list;
}

void packages_free(PackageList *list) {
  free(list->items);
  free(list->text);
  free(list->input_text);
  list_free(&list->input_paths);
  list_free(&list->input_attributes);
  *list = (PackageList){0};
}

/* An installed package and the best attribute found for it. */
typedef struct {
  Package *package;
  const char *attribute;
  int score;
} Naming;

static int compare_namings(const void *a, const void *b) {
  return strcmp(((const Naming *)a)->package->pname, ((const Naming *)b)->package->pname);
}

/* Considers an entry for the installed packages whose pname is `pname`. */
static void consider(Naming *namings, size_t count, const Entry *entry, const char *pname) {
  size_t low = 0, high = count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (strcmp(namings[middle].package->pname, pname) < 0) low = middle + 1;
    else high = middle;
  }
  for (; low < count && strcmp(namings[low].package->pname, pname) == 0; low++) {
    Naming *naming = &namings[low];
    /* The attribute that is the pname, then one of the same version, then any. */
    int score = strcmp(entry->attr, pname) == 0 ? 3 : strcmp(entry->version, naming->package->version) == 0 ? 2 : 1;
    if (score < naming->score) continue;
    if (score == naming->score && !attr_is_better(entry->attr, naming->attribute)) continue;
    naming->score = score;
    naming->attribute = entry->attr;
  }
}

/* The attribute of a flake input's package, or NULL. */
static const char *input_attribute(const PackageList *list, const Package *package) {
  const char *best = NULL;
  for (size_t i = 0; i < list->input_paths.count; i++) {
    const char *attribute = list->input_attributes.items[i];
    if (list_has(&package->paths, list->input_paths.items[i]) && (!best || attr_is_better(attribute, best)))
      best = attribute;
  }
  return best;
}

void packages_match(const PackageList *list, Installed *installed) {
  Naming *namings = mem_resize(NULL, installed->count, sizeof *namings);
  for (size_t i = 0; i < installed->count; i++) namings[i] = (Naming){.package = &installed->items[i]};
  if (installed->count) qsort(namings, installed->count, sizeof *namings, compare_namings);
  for (size_t i = 0; i < list->nixpkgs_count; i++) {
    const Entry *entry = &list->items[i];
    consider(namings, installed->count, entry, entry->pname);
    if (strcmp(entry->attr, entry->pname) != 0) consider(namings, installed->count, entry, entry->attr);
  }
  for (size_t i = 0; i < installed->count; i++) {
    Package *package = namings[i].package;
    const char *exact = input_attribute(list, package), *attribute = exact ? exact : namings[i].attribute;
    if (attribute) package->attribute = str_copy(attribute);
  }
  free(namings);
}
