#include "search.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "match.h"
#include "rows.h"
#include "shared.h"
#include "update.h"

enum { TERMINAL_LIMIT = 20 };

typedef struct {
  Entry entry;
  int order; /* lower is better: a Rank, or the number of edits */
  int naming; /* 0: a word is its own name; 1: starts it; 2: neither, but perhaps its pname */
  bool installed;
} Result;

typedef struct {
  Result *items;
  size_t count;
} Results;

/* Where a word is looked for. Names in sets would hide the better known ones at the top level, so
 * similar ones are only shown if there is nothing else. */
typedef enum { MATCHING, SIMILAR, SIMILAR_IN_SET } Kind;

static int count_word_edits(const Entry *entry, const char *word, Kind kind) {
  return kind == SIMILAR ? match_similar(entry, word) : match_similar_in_set(entry, word);
}

/* The edits needed for all words to match, or -1. */
static int count_edits(const Entry *entry, const StrList *words, Kind kind) {
  int total = 0;
  for (size_t i = 0; i < words->count; i++) {
    StrList word = {&words->items[i], 1};
    int edits = match_entry(entry, &word) != NO_MATCH ? 0 : count_word_edits(entry, words->items[i], kind);
    if (edits < 0) return -1;
    total += edits;
  }
  return total;
}

static int rank_naming(const Entry *entry, const StrList *words) {
  const char *name = entry_own_name(entry);
  int best = 2;
  for (size_t i = 0; i < words->count; i++) {
    if (strcasecmp(name, words->items[i]) == 0) return 0;
    if (str_starts(name, words->items[i])) best = 1;
  }
  return best;
}

/* The packages that match, or have a similar name instead. */
static Results find_packages(const PackageList *packages, const StrList *words, Kind kind) {
  Results results = {0};
  for (size_t i = 0; i < packages->count; i++) {
    const Entry *entry = &packages->items[i];
    int order = kind == MATCHING ? (int)match_entry(entry, words) : count_edits(entry, words, kind);
    if (order < 0 || (kind == MATCHING && order == NO_MATCH)) continue;
    results.items = array_grow(results.items, results.count, sizeof *results.items);
    results.items[results.count++] = (Result){.entry = *entry, .order = order, .naming = rank_naming(entry, words)};
  }
  return results;
}

static void mark_installed(Results *results, const App *app, const PackageList *packages) {
  Installed installed = load_installed(app);
  packages_match(packages, &installed);
  StrList names = {0};
  for (size_t i = 0; i < installed.count; i++)
    list_add(&names, installed.items[i].attribute ? installed.items[i].attribute : installed.items[i].pname);
  list_sort(&names);
  for (size_t i = 0; i < results->count; i++)
    results->items[i].installed = list_has_sorted(&names, results->items[i].entry.attr);
}

static int compare_results(const void *a, const void *b) {
  const Result *x = a, *y = b;
  if (x->order != y->order) return x->order - y->order;
  bool x_top = entry_top_level(&x->entry), y_top = entry_top_level(&y->entry);
  if (x_top != y_top) return x_top ? -1 : 1;
  if (x->naming != y->naming) return x->naming - y->naming;
  return compare_names(x->entry.attr, y->entry.attr);
}

static bool from_input(const Entry *entry) {
  return strchr(entry->attr, '#') != NULL;
}

/* Packages in nixpkgs with the same own name and version, the best attribute first. */
static int compare_duplicates(const void *a, const void *b) {
  const Entry *x = &((const Result *)a)->entry, *y = &((const Result *)b)->entry;
  int order = (int)from_input(x) - (int)from_input(y);
  if (!order) order = strcmp(entry_own_name(x), entry_own_name(y));
  if (!order) order = strcmp(x->version, y->version);
  if (!order) order = attr_is_better(x->attr, y->attr) ? -1 : 1;
  return order;
}

static void merge_duplicates(Results *results) {
  size_t kept = 0;
  if (results->count) qsort(results->items, results->count, sizeof *results->items, compare_duplicates);
  for (size_t i = 0; i < results->count; i++) {
    Result *result = &results->items[i], *last = kept ? &results->items[kept - 1] : NULL;
    if (!last || from_input(&result->entry) || strcmp(last->entry.version, result->entry.version) != 0 ||
        strcmp(entry_own_name(&last->entry), entry_own_name(&result->entry)) != 0) {
      results->items[kept++] = *result;
      continue;
    }
    if (result->order < last->order) last->order = result->order;
    if (last->installed || !result->installed) continue;
    last->entry = result->entry; /* so that the mark is on the right attribute */
    last->naming = result->naming;
    last->installed = true;
  }
  results->count = kept;
}

/* A positive number, or 0 if the text is not one. */
static size_t parse_limit(const char *text) {
  char *end;
  long number = strtol(text, &end, 10);
  return *end == '\0' && number > 0 ? (size_t)number : 0;
}

static const char *join_words(const StrList *words) {
  const char *text = words->items[0];
  for (size_t i = 1; i < words->count; i++) text = str_format("%s %s", text, words->items[i]);
  return text;
}

static void print_results(const Results *results, size_t limit, const App *app) {
  Table *table = table_new(3);
  const char *installed = app->ui.terminal ? "[installed]" : "installed";
  for (size_t i = 0; i < results->count && i < limit; i++) {
    const Result *result = &results->items[i];
    const char *cells[] = {result->entry.attr, result->entry.version, result->installed ? installed : ""};
    table_add(table, cells, result->entry.description);
  }
  table_print(table, &app->ui);
}

int command_search(const App *app, int argc, char **argv) {
  static const struct option options[] = {{"all", no_argument, NULL, 'a'}, {"limit", required_argument, NULL, 'l'},
                                         {"update", no_argument, NULL, 'u'}, {0}};
  bool update = false;
  size_t limit = app->ui.terminal ? TERMINAL_LIMIT : SIZE_MAX;
  for (int option; (option = next_option(argc, argv, options)) != -1;) {
    if (option == '?') return ERROR;
    if (option == 'u') update = true;
    if (option == 'u') continue;
    limit = option == 'a' ? SIZE_MAX : parse_limit(optarg);
    if (limit > 0) continue;
    ui_error("--limit needs a number above 0");
    return ERROR;
  }
  StrList words = {argv + optind, (size_t)(argc - optind)};
  if ((words.count == 0 && !update) || list_has(&words, "")) {
    ui_error(words.count ? "a search word cannot be empty" : "search needs a word");
    return ERROR;
  }

  update_packages(&app->config, update);
  PackageList packages = packages_load(&app->config);
  if (packages.count == 0) {
    ui_error("no package list yet; run: n$ search --update");
    packages_free(&packages);
    return ERROR;
  }
  if (words.count == 0) {
    ui_note("The package list has %zu packages.", packages.count);
    packages_free(&packages);
    return FOUND;
  }

  bool has_set = false;
  Results results = find_packages(&packages, &words, MATCHING);
  bool similar = results.count == 0;
  if (similar) results = find_packages(&packages, &words, SIMILAR);
  if (results.count == 0) results = find_packages(&packages, &words, SIMILAR_IN_SET);
  if (results.count) mark_installed(&results, app, &packages);
  for (size_t i = 0; i < words.count; i++) has_set = has_set || strpbrk(words.items[i], ".#");
  if (!has_set) merge_duplicates(&results);
  if (results.count) qsort(results.items, results.count, sizeof *results.items, compare_results);

  const char *text = join_words(&words);
  if (results.count == 0) ui_error("no package matches \"%s\"", text);
  else if (similar) ui_note("No match for \"%s\". Similar names:", text);
  print_results(&results, limit, app);
  if (results.count > limit) ui_hint(&app->ui, "%zu more; use --all or --limit N", results.count - limit);
  if (!update) remind_update(&app->config);
  packages_free(&packages);
  return results.count ? FOUND : NOTHING;
}

/* The packages with a similar name, or with this name in a set. */
static Results find_similar(const PackageList *packages, const char *name, Kind kind) {
  Results results = {0};
  for (size_t i = 0; i < packages->count; i++) {
    const Entry *entry = &packages->items[i];
    int edits = strcasecmp(entry_own_name(entry), name) == 0 ? 0 : count_word_edits(entry, name, kind);
    if (edits < 0 || strcmp(entry->attr, name) == 0) continue;
    results.items = array_grow(results.items, results.count, sizeof *results.items);
    results.items[results.count++] = (Result){.entry = *entry, .order = edits};
  }
  return results;
}

void print_unknown(const char *name, const PackageList *packages) {
  const char *names = "";
  Results similar = find_similar(packages, name, SIMILAR);
  if (similar.count == 0) similar = find_similar(packages, name, SIMILAR_IN_SET);
  if (similar.count) qsort(similar.items, similar.count, sizeof *similar.items, compare_results);
  for (size_t i = 0; i < similar.count && i < 3; i++)
    names = str_format("%s%s%s", names, i ? ", " : "; similar names: ", similar.items[i].entry.attr);
  ui_error("no package \"%s\"%s", name, names);
}
