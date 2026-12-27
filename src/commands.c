#include "commands.h"

#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "index.h"
#include "match.h"
#include "profiles.h"
#include "run.h"
#include "store_path.h"
#include "str.h"
#include "update.h"

enum { FOUND = 0, NOTHING = 1, ERROR = 2 };

/* ---- Shared by several commands ---- */

/* The next option's value, -1 after the last one, or '?' after printing an error. */
static int next_option(int argc, char **argv, const struct option *options) {
  opterr = 0;
  int option = getopt_long(argc, argv, ":", options, NULL);
  if (option == '?') ui_error("unknown option %s; see: n$ --help", argv[optind - 1]);
  if (option == ':') ui_error("%s needs a value", argv[optind - 1]);
  return option == ':' ? '?' : option;
}

/* The only argument of a command without options, or NULL after printing an error. */
static const char *only_argument(int argc, char **argv, const char *what) {
  static const struct option none[] = {{0}};
  int option = next_option(argc, argv, none);
  if (option == '?') return NULL;
  if (argc - optind == 1 && *argv[optind]) return argv[optind];
  ui_error("%s needs one %s", argv[0], what);
  return NULL;
}

/* Opens the index, and tells whether it is out of date. */
static Db *open_index(const App *app, bool required, bool *outdated) {
  Db *db = index_open(required);
  char *identity = profiles_identity();
  *outdated = db && !index_is_current(db, &app->config, identity);
  free(identity);
  return db;
}

static void hint_outdated(const App *app, bool outdated) {
  if (outdated) ui_hint(&app->ui, "index is out of date; run: n$");
}

/* The installed packages, with attributes and marks if there is an index. */
static Installed load_installed(const App *app, bool *outdated) {
  Db *db = open_index(app, false, outdated);
  Installed installed = installed_load(db);
  db_close(db);
  return installed;
}

/* ---- Rows of name, version and mark ---- */

typedef struct {
  char *name, *version;
  const char *mark; /* one of row_marks */
} Row;

typedef struct {
  Row *items;
  size_t count;
} Rows;

/* When rows are merged, the first of these is kept. */
static const char *const row_marks[] = {"manual", "automatic", "", "dependency"};

static void rows_add(Rows *rows, const char *name, const char *version, const char *mark) {
  if (rows->count % 256 == 0) rows->items = mem_resize(rows->items, rows->count + 256, sizeof *rows->items);
  rows->items[rows->count++] = (Row){str_copy(name), str_copy(version), mark};
}

static int mark_order(const char *mark) {
  int i = 0;
  while (strcmp(row_marks[i], mark) != 0) i++;
  return i;
}

static int compare_names(const char *a, const char *b) {
  int order = strcasecmp(a, b);
  return order ? order : strcmp(a, b);
}

static int compare_rows(const void *a, const void *b) {
  const Row *x = a, *y = b;
  int order = compare_names(x->name, y->name);
  if (!order) order = strcmp(x->version, y->version);
  return order ? order : mark_order(x->mark) - mark_order(y->mark);
}

/* Prints the rows in order, each name and version once, and frees them. */
static void rows_print(Rows *rows, const App *app) {
  Table *table = table_new(3);
  if (rows->count) qsort(rows->items, rows->count, sizeof *rows->items, compare_rows);
  for (size_t i = 0; i < rows->count; i++) {
    const Row *row = &rows->items[i], *last = i ? row - 1 : NULL;
    if (last && strcmp(row->name, last->name) == 0 && strcmp(row->version, last->version) == 0) continue;
    /* On a terminal, only what is unusual is marked. */
    bool hide = app->ui.terminal && strcmp(row->mark, "manual") == 0;
    table_add(table, (const char *[]){row->name, row->version, hide ? "" : row->mark}, NULL);
  }
  table_print(table, &app->ui);
  for (size_t i = 0; i < rows->count; i++) {
    free(rows->items[i].name);
    free(rows->items[i].version);
  }
  free(rows->items);
  *rows = (Rows){0};
}

/* ---- list ---- */

static const char *mark_name(Mark mark) {
  return mark == MARK_MANUAL ? "manual" : mark == MARK_AUTOMATIC ? "automatic" : "";
}

/* Says why packages chosen by hand cannot be told apart. */
static void explain_unknown_marks(const App *app) {
  bool outdated;
  Db *db = open_index(app, false, &outdated);
  db_close(db);
  const char *problem = "cannot tell which system or Home Manager packages were chosen by hand";
  if (!db) ui_error("%s: no index yet; run: n$", problem);
  else if (!*app->config.flake) ui_error("%s: no system configuration; set it with: n$ config --flake FLAKE", problem);
  else ui_error("%s: %s could not be read by the last update, or does not cover this computer", problem, app->config.flake);
}

static bool add_dependencies(Rows *rows, const Installed *installed, const char *pattern) {
  StrList closure = {0};
  bool succeeded = store_query("--requisites", &installed->profiles, &closure);
  for (size_t i = 0; i < closure.count; i++) {
    const char *path = closure.items[i];
    if (is_part_of_profile(installed, path) || installed_owner(installed, path)) continue;
    StoreName name = store_name_parse(path);
    if (!pattern || match_pattern(name.pname, pattern)) rows_add(rows, name.pname, name.version, "dependency");
    store_name_free(&name);
  }
  list_free(&closure);
  return succeeded;
}

int command_list(const App *app, int argc, char **argv) {
  static const struct option options[] = {
    {"installed", no_argument, NULL, 'i'},        {"manual", no_argument, NULL, 'm'},
    {"manual-installed", no_argument, NULL, 'm'}, {"deps", no_argument, NULL, 'd'},
    {0},
  };
  bool only_manual = false, dependencies = false;
  for (int option; (option = next_option(argc, argv, options)) != -1;) {
    if (option == '?') return ERROR;
    if (option == 'm') only_manual = true;
    if (option == 'd') dependencies = true;
  }
  if (argc - optind > 1) {
    ui_error("list takes one pattern");
    return ERROR;
  }
  const char *pattern = argv[optind]; /* may be NULL */

  bool outdated, unknown = false;
  Installed installed = load_installed(app, &outdated);
  Rows rows = {0};
  for (size_t i = 0; i < installed.count; i++) {
    const Package *package = &installed.items[i];
    if (pattern && !match_pattern(package->name, pattern) && !match_pattern(package->pname, pattern)) continue;
    if (package->mark == MARK_UNKNOWN) unknown = true;
    if (only_manual && package->mark != MARK_MANUAL) continue;
    rows_add(&rows, package->name, package->version, mark_name(package->mark));
  }
  bool failed = installed.failed;
  if (dependencies && !only_manual && !failed) failed = !add_dependencies(&rows, &installed, pattern);
  installed_free(&installed);

  bool found = rows.count > 0;
  rows_print(&rows, app);
  if (failed) return ERROR;
  if (only_manual && unknown) explain_unknown_marks(app);
  else if (!found && pattern) ui_error("no installed package matches \"%s\"", pattern);
  hint_outdated(app, outdated);
  return found ? FOUND : NOTHING;
}

/* ---- path ---- */

static bool has_file(const char *folder, const char *file) {
  char *path = str_format("%s/%s", folder, file);
  bool found = access(path, F_OK) == 0;
  free(path);
  return found;
}

/* The store path of one output. Without a name: the one with bin, else the main one. */
static const char *choose_output(const Package *package, const char *output) {
  const char *chosen = NULL;
  for (size_t i = 0; i < package->paths.count; i++) {
    const char *path = package->paths.items[i];
    if (!output && has_file(path, "bin")) return path;
    StoreName name = store_name_parse(path);
    bool is_main = !*name.output || strcmp(name.output, "out") == 0;
    bool wanted = output && strcmp(output, "out") != 0 ? strcmp(name.output, output) == 0 : is_main;
    store_name_free(&name);
    if (wanted) chosen = path;
  }
  return chosen || output ? chosen : package->paths.items[0];
}

int command_path(const App *app, int argc, char **argv) {
  static const struct option options[] = {{"output", required_argument, NULL, 'o'}, {0}};
  const char *output = NULL;
  for (int option; (option = next_option(argc, argv, options)) != -1; output = optarg)
    if (option == '?') return ERROR;
  if (argc - optind != 1) {
    ui_error("path needs one package");
    return ERROR;
  }
  const char *name = argv[optind];

  bool outdated;
  Installed installed = load_installed(app, &outdated);
  StrList others = {0};
  const Package *package = installed_find(&installed, name, &others);
  const char *path = package ? choose_output(package, output) : NULL;
  if (path) {
    puts(path);
    if (others.count) ui_note("n$: several installed packages match \"%s\"; using %s, not:", name, path);
    for (size_t i = 0; i < others.count; i++) ui_note("  %s", others.items[i]);
  } else if (package) {
    ui_error("%s is installed without an output named \"%s\"", name, output);
  } else if (!installed.failed) {
    ui_error("\"%s\" is not installed", name);
  }
  hint_outdated(app, outdated);
  int code = path ? FOUND : installed.failed ? ERROR : NOTHING;
  list_free(&others);
  installed_free(&installed);
  return code;
}

/* ---- has ---- */

#define DESKTOP_FOLDER "share/applications"
#define DESKTOP_SUFFIX ".desktop"

/* Replaces the first link in a store path by its target. False if there is none. */
static bool follow_one_link(char **path) {
  char *root = store_path_root(*path);
  if (!root) return false;
  size_t end = strlen(root);
  free(root);
  for (;;) {
    char target[PATH_MAX];
    char *start = str_format("%.*s", (int)end, *path);
    ssize_t length = readlink(start, target, sizeof target - 1);
    if (length > 0) {
      target[length] = '\0';
      *strrchr(start, '/') = '\0';
      char *followed = str_format("%s%s%s%s", *target == '/' ? "" : start, *target == '/' ? "" : "/", target,
                                  *path + end);
      free(start);
      free(*path);
      *path = followed;
      return true;
    }
    free(start);
    if ((*path)[end] == '\0') return false;
    end += 1 + strcspn(*path + end + 1, "/");
  }
}

/* The installed package that a profile's file leads to, or NULL. */
static const Package *follow_to_package(const Installed *installed, const char *profile, const char *file) {
  enum { MOST_LINKS = 40 };
  if (!has_file(profile, file)) return NULL;
  char *path = str_format("%s/%s", profile, file);
  const Package *package = NULL;
  for (int i = 0; i < MOST_LINKS && !package; i++) {
    char *root = store_path_root(path);
    package = root ? installed_owner(installed, root) : NULL;
    free(root);
    if (!package && !follow_one_link(&path)) break;
  }
  free(path);
  return package;
}

/* The profiles in the order in which the shell looks for commands in them. */
static StrList profiles_by_use(const Installed *installed) {
  StrList ordered = {0};
  const char *variable = getenv("PATH");
  char *folders = str_copy(variable ? variable : ""), *rest = folders;
  for (char *folder; (folder = str_next(&rest, ':'));) {
    size_t length = strlen(folder);
    if (length <= 4 || strcmp(folder + length - 4, "/bin") != 0) continue;
    folder[length - 4] = '\0'; /* bin itself may be a link that leaves the profile */
    char *profile = realpath(folder, NULL);
    if (profile && list_has(&installed->profiles, profile) && !list_has(&ordered, profile))
      list_add(&ordered, profile);
    free(profile);
  }
  free(folders);
  for (size_t i = 0; i < installed->profiles.count; i++)
    if (!list_has(&ordered, installed->profiles.items[i])) list_add(&ordered, installed->profiles.items[i]);
  return ordered;
}

static bool has_in_any_output(const Package *package, const char *file) {
  for (size_t i = 0; i < package->paths.count; i++)
    if (has_file(package->paths.items[i], file)) return true;
  return false;
}

/* Adds the package whose copy of file is used, then those whose copies are hidden. */
static bool add_providers(Table *table, const Installed *installed, const StrList *profiles, const char *file) {
  const Package *used = NULL;
  for (size_t i = 0; i < profiles->count && !used; i++)
    used = follow_to_package(installed, profiles->items[i], file);
  if (!used) return false;
  table_add(table, (const char *[]){used->name, used->version, file, ""}, NULL);
  for (size_t i = 0; i < installed->count; i++) {
    const Package *package = &installed->items[i];
    if (package != used && has_in_any_output(package, file))
      table_add(table, (const char *[]){package->name, package->version, file, "hidden"}, NULL);
  }
  return true;
}

/* The profiles' desktop entries with part in their name. */
static StrList find_desktop_entries(const StrList *profiles, const char *part) {
  StrList files = {0};
  for (size_t i = 0; i < profiles->count; i++) {
    char *folder = str_format("%s/" DESKTOP_FOLDER, profiles->items[i]);
    DIR *entries = opendir(folder);
    for (struct dirent *entry; entries && (entry = readdir(entries));) {
      const char *suffix = strrchr(entry->d_name, '.');
      if (!suffix || strcmp(suffix, DESKTOP_SUFFIX) != 0 || !str_contains(entry->d_name, part)) continue;
      char *file = str_format(DESKTOP_FOLDER "/%s", entry->d_name);
      if (!list_has(&files, file)) list_add(&files, file);
      free(file);
    }
    if (entries) closedir(entries);
    free(folder);
  }
  list_sort(&files);
  return files;
}

int command_has(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "command or desktop entry");
  if (!name) return ERROR;
  bool outdated, found = false;
  Installed installed = load_installed(app, &outdated);
  StrList profiles = profiles_by_use(&installed);
  Table *table = table_new(4);

  if (!strchr(name, '/')) {
    static const char *const formats[] = {"bin/", DESKTOP_FOLDER "/", DESKTOP_FOLDER "/"};
    static const char *const suffixes[] = {"", "", DESKTOP_SUFFIX};
    for (int i = 0; i < 3; i++) {
      char *file = str_format("%s%s%s", formats[i], name, suffixes[i]);
      if (add_providers(table, &installed, &profiles, file)) found = true;
      free(file);
    }
    StrList files = {0};
    if (!found) files = find_desktop_entries(&profiles, name);
    for (size_t i = 0; i < files.count; i++)
      if (add_providers(table, &installed, &profiles, files.items[i])) found = true;
    list_free(&files);
  }

  table_print(table, &app->ui);
  int code = found ? FOUND : installed.failed ? ERROR : NOTHING;
  if (code == NOTHING) ui_error("no installed package provides \"%s\"", name);
  hint_outdated(app, outdated);
  list_free(&profiles);
  installed_free(&installed);
  return code;
}

/* ---- search ---- */

enum { TERMINAL_LIMIT = 20, OLD_AFTER_DAYS = 5, SECONDS_PER_DAY = 86400 };

typedef struct {
  char *text; /* holds the fields of entry */
  Entry entry;
  int order; /* lower is better: a Rank, or the number of edits */
  bool installed;
} Result;

typedef struct {
  const StrList *words;
  bool similar; /* look for similar names instead */
  Result *items;
  size_t count;
} Results;

/* The edits needed for all words to match, or -1. */
static int count_edits(const Entry *entry, const StrList *words) {
  int total = 0;
  for (size_t i = 0; i < words->count; i++) {
    StrList word = {&words->items[i], 1};
    int edits = match_entry(entry, &word) != NO_MATCH ? 0 : match_similar(entry, words->items[i]);
    if (edits < 0) return -1;
    total += edits;
  }
  return total;
}

static void visit_package(const char *key, const char *value, void *context) {
  Results *results = context;
  size_t attr_length = strlen(key) - strlen("pkg:");
  char *text = str_format("%s\t%s", key + strlen("pkg:"), value);
  text[attr_length] = '\0';
  char *rest = text + attr_length + 1;
  Entry entry = {.attr = text};
  entry.pname = str_next(&rest, '\t');
  entry.version = rest ? str_next(&rest, '\t') : "";
  entry.description = rest ? rest : "";

  int order = results->similar ? count_edits(&entry, results->words) : (int)match_entry(&entry, results->words);
  if (order < 0 || (!results->similar && order == NO_MATCH)) {
    free(text);
    return;
  }
  if (results->count % 256 == 0)
    results->items = mem_resize(results->items, results->count + 256, sizeof *results->items);
  results->items[results->count++] = (Result){.text = text, .entry = entry, .order = order};
}

static void visit_installed(const char *key, const char *value, void *context) {
  (void)key;
  list_add(context, value);
}

/* Reads the matching packages from the index. */
static Results find_packages(Db *db, const StrList *words, bool similar) {
  Results results = {.words = words, .similar = similar};
  StrList installed = {0};
  db_each(db, "pkg:", visit_package, &results);
  db_each(db, "path:", visit_installed, &installed);
  list_sort(&installed);
  for (size_t i = 0; i < results.count; i++)
    results.items[i].installed = list_has_sorted(&installed, results.items[i].entry.attr);
  list_free(&installed);
  return results;
}

static void results_free(Results *results) {
  for (size_t i = 0; i < results->count; i++) free(results->items[i].text);
  free(results->items);
  *results = (Results){0};
}

static int compare_results(const void *a, const void *b) {
  const Result *x = a, *y = b;
  if (x->order != y->order) return x->order - y->order;
  bool x_top = entry_top_level(&x->entry), y_top = entry_top_level(&y->entry);
  if (x_top != y_top) return x_top ? -1 : 1;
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
    last->installed = last->installed || result->installed;
    if (result->order < last->order) last->order = result->order;
    free(result->text);
  }
  results->count = kept;
}

/* The days since the last update if that is too long ago, else 0. */
static long days_if_old(Db *db) {
  char *updated = db_get(db, "meta:updated");
  long long age = updated ? (long long)time(NULL) - atoll(updated) : 0;
  free(updated);
  return age > OLD_AFTER_DAYS * SECONDS_PER_DAY ? (long)(age / SECONDS_PER_DAY) : 0;
}

/* A positive number, or 0 if the text is not one. */
static size_t parse_limit(const char *text) {
  char *end;
  long number = strtol(text, &end, 10);
  return *end == '\0' && number > 0 ? (size_t)number : 0;
}

static char *join_words(const StrList *words) {
  char *text = str_copy(words->items[0]);
  for (size_t i = 1; i < words->count; i++) {
    char *longer = str_format("%s %s", text, words->items[i]);
    free(text);
    text = longer;
  }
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
  static const struct option options[] = {{"all", no_argument, NULL, 'a'}, {"limit", required_argument, NULL, 'l'}, {0}};
  size_t limit = app->ui.terminal ? TERMINAL_LIMIT : SIZE_MAX;
  for (int option; (option = next_option(argc, argv, options)) != -1;) {
    if (option == '?') return ERROR;
    limit = option == 'a' ? SIZE_MAX : parse_limit(optarg);
    if (limit > 0) continue;
    ui_error("--limit needs a number above 0");
    return ERROR;
  }
  StrList words = {argv + optind, (size_t)(argc - optind)};
  if (words.count == 0 || list_has(&words, "")) {
    ui_error(words.count ? "a search word cannot be empty" : "search needs a word");
    return ERROR;
  }

  bool outdated, has_set = false;
  Db *db = open_index(app, true, &outdated);
  if (!db) return ERROR;
  long days = days_if_old(db);
  Results results = find_packages(db, &words, false);
  bool similar = results.count == 0;
  if (similar) results = find_packages(db, &words, true);
  db_close(db);

  for (size_t i = 0; i < words.count; i++) has_set = has_set || strpbrk(words.items[i], ".#");
  if (!has_set) merge_duplicates(&results);
  if (results.count) qsort(results.items, results.count, sizeof *results.items, compare_results);

  char *text = join_words(&words);
  if (results.count == 0) ui_error("no package matches \"%s\"", text);
  else if (similar) ui_note("No match for \"%s\". Similar names:", text);
  free(text);
  print_results(&results, limit, app);
  if (results.count > limit) ui_hint(&app->ui, "%zu more; use --all or --limit N", results.count - limit);
  if (days) ui_warn("index was last updated %ld days ago; run: n$", days);
  hint_outdated(app, outdated);
  int code = results.count ? FOUND : NOTHING;
  results_free(&results);
  return code;
}

/* ---- info, deps and used-by ---- */

/* Says that there is no such package, with up to three similar names. */
static void print_unknown(const char *name, Db *db) {
  char *names = str_copy("");
  Results similar = {0};
  if (db) similar = find_packages(db, &(StrList){(char *[]){(char *)name}, 1}, true);
  if (similar.count) qsort(similar.items, similar.count, sizeof *similar.items, compare_results);
  for (size_t i = 0; i < similar.count && i < 3; i++) {
    char *longer = str_format("%s%s%s", names, i ? ", " : "; similar names: ", similar.items[i].entry.attr);
    free(names);
    names = longer;
  }
  ui_error("no package \"%s\"%s", name, names);
  results_free(&similar);
  free(names);
}

/* Asks Nix about a package. Returns the rows of info.nix, or NULL with *code set
 * after printing why not. */
static char *query_info(const App *app, const char *name, int *code) {
  NixArg args[] = {{"nixpkgs", app->config.nixpkgs}, {"flake", app->config.flake}, {"attr", name}};
  char *problem = NULL;
  char *rows = run_nix_file("info.nix", args, 3, &problem);
  if (rows && *rows) return rows;
  if (rows) {
    Db *db = index_open(false);
    print_unknown(name, db);
    db_close(db);
  } else {
    ui_error("%s", problem);
  }
  *code = rows ? NOTHING : ERROR;
  free(rows);
  free(problem);
  return NULL;
}

/* The installed package with one of these store paths, else the one with this name. */
static const Package *find_exact(const Installed *installed, const StrList *paths, const char *name) {
  for (size_t i = 0; i < paths->count; i++) {
    const Package *package = installed_owner(installed, paths->items[i]);
    if (package) return package;
  }
  const Package *package = installed_find(installed, name, NULL);
  return package && strcmp(package->name, name) == 0 ? package : NULL;
}

static void add_field(Table *table, const char *name, const char *value) {
  table_add(table, (const char *[]){name, value}, NULL);
}

int command_info(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  int code = FOUND;
  char *rows = query_info(app, name, &code), *rest = rows;
  if (!rows) return code;

  Table *table = table_new(2);
  StrList paths = {0};
  const char *version = "";
  add_field(table, "name", name);
  for (char *row; (row = str_next(&rest, '\n'));) {
    const char *field = str_next(&row, '\t');
    if (!row) continue;
    if (strcmp(field, "version") == 0) version = row;
    if (strcmp(field, "path") == 0) list_add(&paths, row);
    else add_field(table, field, row);
  }
  const char *input_end = strchr(name, '#');
  char *from = input_end ? str_format("flake input %.*s", (int)(input_end - name), name) : str_copy("nixpkgs");
  add_field(table, "from", from);
  free(from);

  bool outdated;
  Installed installed = load_installed(app, &outdated);
  const Package *package = find_exact(&installed, &paths, name);
  Mark mark = package ? package->mark : MARK_UNKNOWN;
  if (!installed.failed)
    add_field(table, "installed", !package ? "no" : mark == MARK_MANUAL ? "yes, by hand"
                                  : mark == MARK_AUTOMATIC ? "yes, automatic" : "yes");
  if (package && strcmp(package->version, version) != 0) add_field(table, "installed version", package->version);
  table_print(table, &app->ui);
  hint_outdated(app, outdated);
  installed_free(&installed);
  list_free(&paths);
  free(rows);
  return code;
}

/* Adds each store path under the name it is known by, except own's (may be NULL). */
static void rows_add_others(Rows *rows, const Installed *installed, const StrList *paths, const StoreName *own) {
  for (size_t i = 0; i < paths->count; i++) {
    const char *path = paths->items[i];
    StoreName name = store_name_parse(path);
    bool is_own = own && strcmp(name.pname, own->pname) == 0 && strcmp(name.version, own->version) == 0;
    const Package *package = installed_owner(installed, path);
    if (package && !is_own) rows_add(rows, package->name, package->version, "");
    else if (!is_own && !is_part_of_profile(installed, path)) rows_add(rows, name.pname, name.version, "dependency");
    store_name_free(&name);
  }
}

/* The store paths of a package that is not installed, from info.nix. */
static bool query_paths(const App *app, const char *name, StrList *paths, int *code) {
  char *rows = query_info(app, name, code), *rest = rows;
  for (char *row; rows && (row = str_next(&rest, '\n'));) {
    const char *field = str_next(&row, '\t');
    if (row && strcmp(field, "path") == 0) list_add(paths, row);
  }
  free(rows);
  if (rows && paths->count == 0) {
    ui_error("%s has no store path on this system", name);
    *code = ERROR;
  }
  return paths->count > 0;
}

int command_deps(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  bool outdated;
  int code = FOUND;
  Installed installed = load_installed(app, &outdated);
  const Package *package = installed_find(&installed, name, NULL);
  StrList paths = {0}, needed = {0};
  Rows rows = {0};
  for (size_t i = 0; package && i < package->paths.count; i++) list_add(&paths, package->paths.items[i]);

  if (installed.failed) code = ERROR;
  else if (package) code = store_query("--references", &paths, &needed) ? FOUND : ERROR;
  else if (query_paths(app, name, &paths, &code)) code = cache_query("--references", &paths, &needed) ? FOUND : ERROR;

  if (code == FOUND) {
    StoreName own = store_name_parse(paths.items[0]);
    rows_add_others(&rows, &installed, &needed, &own);
    store_name_free(&own);
    if (rows.count == 0) {
      ui_error("%s needs no other packages", name);
      code = NOTHING;
    }
  }
  rows_print(&rows, app);
  hint_outdated(app, outdated);
  list_free(&needed);
  list_free(&paths);
  installed_free(&installed);
  return code;
}

/* The pname of the installed package, else what the index says, else the name itself. */
static char *wanted_pname(const App *app, const Package *package, const char *name) {
  if (package) return str_copy(package->pname);
  bool outdated;
  Db *db = open_index(app, false, &outdated);
  char *key = str_format("pkg:%s", name);
  char *value = db ? db_get(db, key) : NULL;
  free(key);
  db_close(db);
  if (!value) return str_copy(name);
  value[strcspn(value, "\t")] = '\0';
  return value;
}

int command_used_by(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  bool outdated;
  Installed installed = load_installed(app, &outdated);
  const Package *package = installed_find(&installed, name, NULL);
  char *pname = wanted_pname(app, package, name);
  StrList closure = {0}, targets = {0}, referrers = {0}, users = {0};
  bool succeeded = !installed.failed && store_query("--requisites", &installed.profiles, &closure);
  list_sort(&closure);

  /* Every output counts, also those that are only a dependency. */
  for (size_t i = 0; i < closure.count; i++) {
    StoreName found = store_name_parse(closure.items[i]);
    if (strcmp(found.pname, pname) == 0 && (!package || strcmp(found.version, package->version) == 0))
      list_add(&targets, closure.items[i]);
    store_name_free(&found);
  }
  succeeded = succeeded && store_query("--referrers", &targets, &referrers);
  for (size_t i = 0; i < referrers.count; i++)
    if (list_has_sorted(&closure, referrers.items[i]) && !list_has_sorted(&targets, referrers.items[i]))
      list_add(&users, referrers.items[i]);
  Rows rows = {0};
  rows_add_others(&rows, &installed, &users, NULL);

  int code = !succeeded ? ERROR : rows.count ? FOUND : NOTHING;
  if (code == NOTHING && targets.count) ui_error("no installed package needs %s", name);
  else if (code == NOTHING) ui_error("nothing installed contains \"%s\"", name);
  rows_print(&rows, app);
  hint_outdated(app, outdated);
  list_free(&users);
  list_free(&referrers);
  list_free(&targets);
  list_free(&closure);
  free(pname);
  installed_free(&installed);
  return code;
}

/* ---- config ---- */

/* Checks a new value and puts it in *setting. False after printing why it cannot be used. */
static bool change_setting(const char *value, char **setting, bool *is_default) {
  *is_default = strcmp(value, "default") == 0;
  if (*is_default) return true;
  if (!*value) {
    ui_error("a setting cannot be empty; use \"default\" to restore it");
    return false;
  }
  char *flake = config_absolute(value);
  RunResult result = run((char *[]){"nix", "--extra-experimental-features", "nix-command flakes", "flake",
                                    "metadata", "--no-write-lock-file", flake, NULL});
  bool usable = result.status == 0;
  if (usable) {
    free(*setting);
    *setting = flake;
  } else {
    char *reason = run_nix_error(&result);
    ui_error("cannot use %s: %s", flake, reason);
    free(reason);
    free(flake);
  }
  run_result_free(&result);
  return usable;
}

int command_config(const App *app, int argc, char **argv) {
  static const struct option options[] = {
    {"flake", required_argument, NULL, 'f'}, {"nixpkgs", required_argument, NULL, 'n'}, {0}};
  Config config = config_load();
  bool flake = false, nixpkgs = false, valid = true;
  for (int option; valid && (option = next_option(argc, argv, options)) != -1;) {
    if (option == '?') valid = false;
    if (option == 'f') flake = valid = change_setting(optarg, &config.flake, &config.flake_is_default);
    if (option == 'n') nixpkgs = valid = change_setting(optarg, &config.nixpkgs, &config.nixpkgs_is_default);
  }
  if (valid && optind < argc) {
    ui_error("config takes only options; see: n$ --help");
    valid = false;
  }
  bool changed = flake || nixpkgs;
  if (valid && changed && !config_save(&config)) {
    ui_error("cannot write the settings: %s", strerror(errno));
    valid = false;
  }
  config_free(&config);
  if (!valid) return ERROR;

  config = config_load(); /* with the defaults filled in */
  const char *is_default = app->ui.terminal ? "(default)" : "default";
  Table *table = table_new(3);
  if (flake || !changed)
    table_add(table, (const char *[]){"flake", config.flake, config.flake_is_default ? is_default : ""}, NULL);
  if (nixpkgs || !changed)
    table_add(table, (const char *[]){"nixpkgs", config.nixpkgs, config.nixpkgs_is_default ? is_default : ""}, NULL);
  table_print(table, &app->ui);
  if (changed) ui_hint(&app->ui, "Run n$ to update the index.");
  config_free(&config);
  return FOUND;
}

/* ---- update ---- */

int command_update(const App *app, int argc, char **argv) {
  static const struct option options[] = {{"if-needed", no_argument, NULL, 'n'}, {0}};
  bool only_if_needed = false;
  for (int option; (option = next_option(argc, argv, options)) != -1; only_if_needed = true)
    if (option == '?') return ERROR;
  if (optind < argc) {
    ui_error("updating the index takes no package; see: n$ --help");
    return ERROR;
  }
  return update_index(&app->config, only_if_needed);
}
