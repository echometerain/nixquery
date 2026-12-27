#include "packages.h"

#include <ctype.h>
#include <stdio.h>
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
  const char *pname; /* to look for in the list: the package's, or that without the interpreter */
  const char *attribute;
  int score;
} Naming;

/* "requests" in "python3.14-requests"; NULL if the name does not start with an interpreter. */
static const char *without_interpreter(const char *pname) {
  const char *c = pname;
  while (islower((unsigned char)*c)) c++;
  if (c == pname || !isdigit((unsigned char)*c)) return NULL;
  while (isdigit((unsigned char)*c) || *c == '.') c++;
  return *c == '-' && c[1] ? c + 1 : NULL;
}

/* Whether an attribute is in a set for the interpreter that a pname starts with. For "python3.14-"
 * that is "python314Packages", "python3Packages" or "pythonPackages", but not "python313Packages". */
static bool fits_interpreter(const char *attribute, const char *pname) {
  while (islower((unsigned char)*pname))
    if (*attribute++ != *pname++) return false;
  const char *end = strrchr(attribute, '.'), *packages = strstr(attribute, "Packages");
  if (!end || !packages || packages > end) return false;
  for (const char *c = attribute; c < end; c++) {
    if (c < packages && !isdigit((unsigned char)*c)) return false;
    if (!isdigit((unsigned char)*c)) continue;
    while (*pname == '.') pname++;
    if (*c != *pname++) return false;
  }
  return true;
}

static int compare_namings(const void *a, const void *b) {
  return strcmp(((const Naming *)a)->pname, ((const Naming *)b)->pname);
}

/* How well an entry fits a package that has its pname, or has its attribute as pname. */
static int fit(const Entry *entry, const Package *package, const char *pname) {
  size_t set_length = package->set ? strlen(package->set) : 0;
  /* The configuration says that it comes from this set. */
  if (set_length && strncmp(entry->attr, package->set, set_length) == 0 && entry->attr[set_length] == '.' &&
      strcmp(entry->attr + set_length + 1, pname) == 0)
    return 5;
  bool same_version = strcmp(entry->version, package->version) == 0;
  if (strcmp(entry->attr, pname) == 0) return same_version ? 4 : 2;
  return same_version ? 3 : 1;
}

/* Whether an entry fits a package named "python3.14-NAME": in a set for that interpreter, or an
 * application at the top level, if the configuration says that it comes from there. */
static bool fits_without_interpreter(const Entry *entry, const Package *package, const char *name) {
  if (strcmp(entry->version, package->version) != 0) return false;
  bool top_level = package->set && strcmp(package->set, "pkgs") == 0;
  return fits_interpreter(entry->attr, package->pname) || (top_level && strcmp(entry->attr, name) == 0);
}

/* Considers an entry for the namings whose pname is `pname`, which need the same version if
 * it is not the entry's own. */
static void consider(Naming *namings, size_t count, const Entry *entry, const char *pname, bool own) {
  size_t low = 0, high = count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (strcmp(namings[middle].pname, pname) < 0) low = middle + 1;
    else high = middle;
  }
  for (; low < count && strcmp(namings[low].pname, pname) == 0; low++) {
    Naming *naming = &namings[low];
    const Package *package = naming->package;
    bool whole = naming->pname == package->pname;
    if (!whole && (!own || !fits_without_interpreter(entry, package, pname))) continue;
    if (!own && strcmp(entry->version, package->version) != 0) continue;
    int score = fit(entry, package, pname);
    if (score < naming->score) continue;
    if (score == naming->score && !attr_is_better(entry->attr, naming->attribute)) continue;
    naming->score = score;
    naming->attribute = entry->attr;
  }
}

/* Some names in the store are longer than the pname: "killall-psmisc" is killall, whose pname is
 * psmisc, and "rustc-wrapper" is rustc. */
static void consider_longer_names(Naming *namings, size_t count, const Entry *entry) {
  /* This is asked for tens of thousands of entries, and nearly always the answer is no. */
  size_t length = strlen(entry->attr), low = 0, high = count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    int order = strncmp(namings[middle].pname, entry->attr, length);
    if (order < 0 || (order == 0 && (unsigned char)namings[middle].pname[length] < '-')) low = middle + 1;
    else high = middle;
  }
  if (low == count || strncmp(namings[low].pname, entry->attr, length) != 0 || namings[low].pname[length] != '-') return;
  const char *const endings[] = {entry->pname, "wrapper"};
  for (int i = 0; i < 2; i++) {
    char name[128];
    if (snprintf(name, sizeof name, "%s-%s", entry->attr, endings[i]) < (int)sizeof name)
      consider(namings, count, entry, name, false);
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
  Naming *namings = mem_resize(NULL, 2 * installed->count, sizeof *namings);
  size_t count = 0;
  for (size_t i = 0; i < installed->count; i++) {
    Package *package = &installed->items[i];
    const char *rest = without_interpreter(package->pname);
    namings[count++] = (Naming){.package = package, .pname = package->pname};
    if (rest) namings[count++] = (Naming){.package = package, .pname = rest};
  }
  if (count) qsort(namings, count, sizeof *namings, compare_namings);
  for (size_t i = 0; i < list->nixpkgs_count; i++) {
    const Entry *entry = &list->items[i];
    consider(namings, count, entry, entry->pname, true);
    if (strcmp(entry->attr, entry->pname) != 0) consider(namings, count, entry, entry->attr, true);
    if (entry_top_level(entry)) consider_longer_names(namings, count, entry);
  }
  for (size_t i = 0; i < count; i++) {
    Package *package = namings[i].package;
    const char *exact = input_attribute(list, package), *attribute = exact ? exact : namings[i].attribute;
    if (attribute && !package->attribute) package->attribute = str_copy(attribute);
  }
  free(namings);
}
