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
#include <unistd.h>

#include "known.h"
#include "match.h"
#include "packages.h"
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
  /* What getopt reads next: afterwards, optind does not always say which one it was. */
  int next = optind;
  while (next < argc && (argv[next][0] != '-' || !argv[next][1])) next++;
  const char *text = next < argc ? argv[next] : "";
  int option = getopt_long(argc, argv, ":", options, NULL);
  if (option == '?') ui_error("unknown option %s; see: n$ --help", text);
  if (option == ':') ui_error("%s needs a value", text);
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

static Installed load_installed(const App *app) {
  Known known = known_load(&app->config);
  Installed installed = installed_load(&known);
  known_free(&known);
  return installed;
}

static void find_attributes(const App *app, Installed *installed) {
  PackageList packages = packages_load(&app->config);
  packages_match(&packages, installed);
  packages_free(&packages);
}

/* The installed packages with their attributes, for commands that accept those. */
static Installed load_matched(const App *app) {
  Installed installed = load_installed(app);
  find_attributes(app, &installed);
  return installed;
}

/* ---- Rows of name, version and mark ---- */

typedef struct {
  char *name, *version;
  const char *mark; /* one of row_marks */
  StrList outputs; /* those meant, "out" for the main one; empty for list */
  /* Only for list: */
  long long size;
  const char *set, *source; /* NULL if unknown; they belong to the installed packages */
  bool hidden;
} Row;

typedef struct {
  Row *items;
  size_t count;
} Rows;

#define DEPENDENCY "dependency" /* for list */
#define IN_PROFILE "profile"    /* for deps and deps-on */
/* When rows are merged, the first of these is kept. */
static const char *const row_marks[] = {"manual", "automatic", IN_PROFILE, "", DEPENDENCY};

static Row *rows_add(Rows *rows, const char *name, const char *version, const char *mark) {
  if (rows->count % 256 == 0) rows->items = mem_resize(rows->items, rows->count + 256, sizeof *rows->items);
  Row *row = &rows->items[rows->count++];
  *row = (Row){.name = str_copy(name), .version = str_copy(version), .mark = mark};
  return row;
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

static void row_free(Row *row) {
  free(row->name);
  free(row->version);
  list_free(&row->outputs);
}

static void rows_free(Rows *rows) {
  for (size_t i = 0; i < rows->count; i++) row_free(&rows->items[i]);
  free(rows->items);
  *rows = (Rows){0};
}

/* Puts the rows in order, with each name and version once. */
static void rows_merge(Rows *rows) {
  if (rows->count) qsort(rows->items, rows->count, sizeof *rows->items, compare_rows);
  size_t count = 0;
  for (size_t i = 0; i < rows->count; i++) {
    Row *row = &rows->items[i], *last = count ? &rows->items[count - 1] : NULL;
    if (!last || strcmp(row->name, last->name) != 0 || strcmp(row->version, last->version) != 0) {
      rows->items[count++] = *row;
      continue;
    }
    last->hidden = last->hidden && row->hidden;
    for (size_t j = 0; j < row->outputs.count; j++)
      if (!list_has(&last->outputs, row->outputs.items[j])) list_add(&last->outputs, row->outputs.items[j]);
    /* A package keeps its own size, whatever else of it is also a dependency. */
    if ((strcmp(row->mark, DEPENDENCY) == 0) == (strcmp(last->mark, DEPENDENCY) == 0)) last->size += row->size;
    row_free(row);
  }
  rows->count = count;
}

/* The row's outputs, such as "bin, lib"; "" if it is only the main one. */
static char *join_outputs(Row *row, const char *separator) {
  char *text = str_copy("");
  if (row->outputs.count == 1 && strcmp(row->outputs.items[0], "out") == 0) return text;
  list_sort(&row->outputs);
  for (size_t i = 0; i < row->outputs.count; i++) {
    char *longer = str_format("%s%s%s", text, i ? separator : "", row->outputs.items[i]);
    free(text);
    text = longer;
  }
  return text;
}

/* Such as "16.2.0 (lib)". */
static char *version_with_outputs(Row *row) {
  char *outputs = join_outputs(row, ", ");
  char *text = *outputs ? str_format("%s (%s)", row->version, outputs) : str_copy(row->version);
  free(outputs);
  return text;
}

/* Prints the rows in order and frees them. When piped, the outputs have their own column. */
static void rows_print(Rows *rows, const App *app) {
  rows_merge(rows);
  bool terminal = app->ui.terminal;
  Table *table = table_new(terminal ? 3 : 4);
  for (size_t i = 0; i < rows->count; i++) {
    Row *row = &rows->items[i];
    char *version = terminal ? version_with_outputs(row) : str_copy(row->version);
    char *outputs = join_outputs(row, ",");
    const char *mark = terminal && strcmp(row->mark, IN_PROFILE) == 0 ? "[in profile]" : row->mark;
    table_add(table, (const char *[]){row->name, version, mark, outputs}, NULL);
    free(version);
    free(outputs);
  }
  table_print(table, &app->ui);
  rows_free(rows);
}

/* ---- list ---- */

static const char *mark_name(Mark mark) {
  return mark == MARK_MANUAL ? "manual" : mark == MARK_AUTOMATIC ? "automatic" : "";
}

/* Says why manually installed packages cannot be told apart. */
static void explain_unknown_marks(const App *app) {
  const char *problem = "cannot tell which system or Home Manager packages were manually installed";
  if (!*app->config.flake) ui_error("%s: no system configuration; set it with: n$ config --flake FLAKE", problem);
  else ui_error("%s: %s could not be read, or does not cover this computer", problem, app->config.flake);
}

static bool add_dependencies(Rows *rows, const Installed *installed, const char *pattern) {
  StrList closure = {0}, chosen = {0}, sizes = {0};
  bool succeeded = store_query("--requisites", &installed->profiles, &closure);
  for (size_t i = 0; i < closure.count; i++) {
    const char *path = closure.items[i];
    if (is_part_of_profile(installed, path) || installed_owner(installed, path)) continue;
    StoreName name = store_name_parse(path);
    if (!pattern || match_pattern(name.pname, pattern)) list_add(&chosen, path);
    store_name_free(&name);
  }
  Running size_query = store_query_start("--size", &chosen);
  StoreName *names = store_names(&chosen); /* meanwhile */
  succeeded = store_query_finish(&size_query, &sizes) && succeeded;
  for (size_t i = 0; succeeded && i < chosen.count && i < sizes.count; i++)
    rows_add(rows, names[i].pname, names[i].version, DEPENDENCY)->size = atoll(sizes.items[i]);
  store_names_free(names, chosen.count);
  list_free(&closure);
  list_free(&chosen);
  list_free(&sizes);
  return succeeded;
}

/* A flake input other than nixpkgs, else what installed the package. */
static const char *source_name(const Package *package) {
  static const char *const names[] = {
    [FROM_SYSTEM] = "system", [FROM_HOME_MANAGER] = "home-manager", [FROM_USER] = "profile", [FROM_DEFAULT] = "default"};
  return *package->input && strcmp(package->input, "nixpkgs") != 0 ? package->input : names[package->origin];
}

/* How list arranges its rows. */
typedef struct {
  bool by_size, by_set, by_source;
} Arrangement;

typedef struct {
  Row row;
  const Arrangement *arrangement;
} Arranged;

/* Unknown ones come last. */
static int compare_groups(const char *a, const char *b) {
  if (!a || !b) return (a == NULL) - (b == NULL);
  return compare_names(a, b);
}

static int compare_group(const Arranged *a, const Arranged *b) {
  int order = a->arrangement->by_source ? compare_groups(a->row.source, b->row.source) : 0;
  return !order && a->arrangement->by_set ? compare_groups(a->row.set, b->row.set) : order;
}

static int compare_arranged(const void *a, const void *b) {
  const Arranged *x = a, *y = b;
  int order = compare_group(x, y);
  if (!order && x->arrangement->by_size) order = (x->row.size < y->row.size) - (x->row.size > y->row.size);
  return order ? order : compare_rows(&x->row, &y->row);
}

/* Such as "kdePackages: 25 packages, 310.2 MiB", for the group that starts here. */
static void add_group_heading(Table *table, const Arranged *first, const Arranged *end) {
  size_t count = 0;
  long long total = 0;
  for (const Arranged *item = first; item < end && compare_group(first, item) == 0; item++, count++) total += item->row.size;
  const char *source = first->row.source ? first->row.source : "unknown source";
  const char *set = first->row.set ? first->row.set : "unknown set";
  bool both = first->arrangement->by_source && first->arrangement->by_set;
  char *size = ui_size(total);
  char *text = str_format("%s%s%s: %zu package%s, %s", first->arrangement->by_source ? source : "", both ? ", " : "",
                          first->arrangement->by_set ? set : "", count, count == 1 ? "" : "s", size);
  table_heading(table, text);
  free(text);
  free(size);
}

static void print_list(Rows *rows, const Arrangement *arrangement, const App *app) {
  rows_merge(rows);
  Arranged *items = mem_resize(NULL, rows->count + 1, sizeof *items);
  for (size_t i = 0; i < rows->count; i++) items[i] = (Arranged){rows->items[i], arrangement};
  qsort(items, rows->count, sizeof *items, compare_arranged);
  Table *table = table_new(7);
  for (size_t i = 0; i < rows->count; i++) {
    const Row *row = &items[i].row;
    bool grouped = arrangement->by_set || arrangement->by_source;
    if (app->ui.terminal && grouped && (i == 0 || compare_group(&items[i - 1], &items[i]) != 0))
      add_group_heading(table, &items[i], items + rows->count);
    /* On a terminal, * is manually installed and ~ a non-profile dependency. */
    const char *mark = row->mark;
    if (app->ui.terminal && strcmp(mark, "manual") == 0) mark = "*";
    if (app->ui.terminal && strcmp(mark, "automatic") == 0) mark = "";
    if (app->ui.terminal && strcmp(mark, DEPENDENCY) == 0) mark = "~";
    char *size = app->ui.terminal ? ui_size(row->size) : str_format("%lld", row->size);
    char *version = ui_dim(&app->ui, row->version);
    table_add(table, (const char *[]){row->name, version, mark, size, row->set ? row->set : "",
                                      row->source ? row->source : "", row->hidden ? "hidden" : ""}, NULL);
    free(version);
    free(size);
  }
  table_print(table, &app->ui);
  free(items);
  rows_free(rows);
}

int command_list(const App *app, int argc, char **argv) {
  static const struct option options[] = {
    {"manual", no_argument, NULL, 'm'}, {"deps", no_argument, NULL, 'd'}, {"size", no_argument, NULL, 'z'},
    {"set", no_argument, NULL, 't'},    {"source", no_argument, NULL, 'o'}, {0}};
  bool only_manual = false, dependencies = false;
  Arrangement arrangement = {0};
  for (int option; (option = next_option(argc, argv, options)) != -1;) {
    if (option == '?') return ERROR;
    if (option == 'm') only_manual = true;
    if (option == 'd') dependencies = true;
    if (option == 'z') arrangement.by_size = true;
    if (option == 't') arrangement.by_set = true;
    if (option == 'o') arrangement.by_source = true;
  }
  if (argc - optind > 1) {
    ui_error("list takes one pattern");
    return ERROR;
  }
  const char *pattern = argv[optind]; /* may be NULL */

  update_installed(&app->config);
  bool unknown = false;
  Installed installed = load_installed(app);
  Rows rows = {0};
  for (size_t i = 0; i < installed.count; i++) {
    const Package *package = &installed.items[i];
    if (pattern && !match_pattern(package->pname, pattern)) continue;
    if (package->mark == MARK_UNKNOWN) unknown = true;
    if (only_manual && package->mark != MARK_MANUAL) continue;
    Row *row = rows_add(&rows, package->pname, package->version, mark_name(package->mark));
    row->size = package->size;
    row->set = *package->set ? package->set : NULL;
    row->source = source_name(package);
    row->hidden = package->hidden;
  }
  bool failed = installed.failed;
  if (dependencies && !only_manual && !failed) failed = !add_dependencies(&rows, &installed, pattern);

  bool found = rows.count > 0;
  print_list(&rows, &arrangement, app);
  installed_free(&installed);
  if (failed) return ERROR;
  if (only_manual && unknown) explain_unknown_marks(app);
  else if (!found && pattern) ui_error("no installed package matches \"%s\"", pattern);
  return found ? FOUND : NOTHING;
}

/* ---- path ---- */

static const Package *find_by_full_name(const App *app, const Installed *installed, const char *name);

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
    const char *own = store_output(path, package->pname, package->version);
    bool is_main = !*own || strcmp(own, "out") == 0;
    bool wanted = output && strcmp(output, "out") != 0 ? strcmp(own, output) == 0 : is_main;
    if (wanted) chosen = path;
  }
  return chosen || output ? chosen : package->paths.items[0];
}

int command_path(const App *app, int argc, char **argv) {
  static const struct option options[] = {{"output", required_argument, NULL, 'o'}, {0}};
  const char *output = NULL;
  for (int option; (option = next_option(argc, argv, options)) != -1; output = optarg)
    if (option == '?') return ERROR;
  if (argc - optind != 1 || !*argv[optind]) {
    ui_error("path needs one package");
    return ERROR;
  }
  const char *name = argv[optind];

  Installed installed = load_matched(app);
  StrList others = {0};
  const Package *package = installed_find(&installed, name, &others);
  if (!package && !installed.failed) package = find_by_full_name(app, &installed, name);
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

/* The package whose copy of a file is used, or NULL. */
static const Package *find_provider(const Installed *installed, const StrList *profiles, const char *file) {
  const Package *provider = NULL;
  for (size_t i = 0; i < profiles->count && !provider; i++)
    provider = follow_to_package(installed, profiles->items[i], file);
  return provider;
}

/* Adds the package whose copy of file is used, then those whose copies are hidden. */
static bool add_providers(Table *table, const Installed *installed, const StrList *profiles, const char *file) {
  const Package *used = find_provider(installed, profiles, file);
  if (!used) return false;
  table_add(table, (const char *[]){used->pname, used->version, file, ""}, NULL);
  for (size_t i = 0; i < installed->count; i++) {
    const Package *package = &installed->items[i];
    if (package != used && has_in_any_output(package, file))
      table_add(table, (const char *[]){package->pname, package->version, file, "hidden"}, NULL);
  }
  return true;
}

/* The profiles' desktop entries with part in their name. The .desktop of either does not count. */
static StrList find_desktop_entries(const StrList *profiles, const char *name) {
  StrList files = {0};
  char *part = str_copy(name), *ending = strrchr(part, '.');
  if (ending && strcmp(ending, DESKTOP_SUFFIX) == 0) *ending = '\0';
  for (size_t i = 0; *part && i < profiles->count; i++) {
    char *folder = str_format("%s/" DESKTOP_FOLDER, profiles->items[i]);
    DIR *entries = opendir(folder);
    for (struct dirent *entry; entries && (entry = readdir(entries));) {
      const char *suffix = strrchr(entry->d_name, '.');
      if (!suffix || strcmp(suffix, DESKTOP_SUFFIX) != 0) continue;
      char *file = str_format(DESKTOP_FOLDER "/%s", entry->d_name);
      char *own_name = str_format("%.*s", (int)(suffix - entry->d_name), entry->d_name);
      if (str_contains(own_name, part) && !list_has(&files, file)) list_add(&files, file);
      free(own_name);
      free(file);
    }
    if (entries) closedir(entries);
    free(folder);
  }
  free(part);
  list_sort(&files);
  return files;
}

int command_has(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "command or desktop entry");
  if (!name) return ERROR;
  bool found = false;
  Installed installed = load_installed(app);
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
  list_free(&profiles);
  installed_free(&installed);
  return code;
}

/* ---- search ---- */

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
    if (results.count % 256 == 0)
      results.items = mem_resize(results.items, results.count + 256, sizeof *results.items);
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
  list_free(&names);
  installed_free(&installed);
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

  char *text = join_words(&words);
  if (results.count == 0) ui_error("no package matches \"%s\"", text);
  else if (similar) ui_note("No match for \"%s\". Similar names:", text);
  free(text);
  print_results(&results, limit, app);
  if (results.count > limit) ui_hint(&app->ui, "%zu more; use --all or --limit N", results.count - limit);
  if (!update) remind_update(&app->config);
  int code = results.count ? FOUND : NOTHING;
  free(results.items);
  packages_free(&packages);
  return code;
}

/* ---- info, deps and deps-on ---- */

/* The packages with a similar name, or with this name in a set. */
static Results find_similar(const PackageList *packages, const char *name, Kind kind) {
  Results results = {0};
  for (size_t i = 0; i < packages->count; i++) {
    const Entry *entry = &packages->items[i];
    int edits = strcasecmp(entry_own_name(entry), name) == 0 ? 0 : count_word_edits(entry, name, kind);
    if (edits < 0 || strcmp(entry->attr, name) == 0) continue;
    results.items = mem_resize(results.items, results.count + 1, sizeof *results.items);
    results.items[results.count++] = (Result){.entry = *entry, .order = edits};
  }
  return results;
}

/* Says that there is no such package, with up to three similar names. */
static void print_unknown(const char *name, const PackageList *packages) {
  char *names = str_copy("");
  Results similar = find_similar(packages, name, SIMILAR);
  if (similar.count == 0) similar = find_similar(packages, name, SIMILAR_IN_SET);
  if (similar.count) qsort(similar.items, similar.count, sizeof *similar.items, compare_results);
  for (size_t i = 0; i < similar.count && i < 3; i++) {
    char *longer = str_format("%s%s%s", names, i ? ", " : "; similar names: ", similar.items[i].entry.attr);
    free(names);
    names = longer;
  }
  ui_error("no package \"%s\"%s", name, names);
  free(similar.items);
  free(names);
}

/* Asks Nix about a package. Its store paths take most of the time: up to a second for a large one. */
static Running start_info(const App *app, const char *name, bool with_paths) {
  NixArg args[] = {{"nixpkgs", app->config.nixpkgs}, {"flake", app->config.flake}, {"attr", name}, {"paths", "yes"}};
  return run_nix_file_start("info.nix", args, with_paths ? 4 : 3);
}

/* Returns the rows of info.nix, or NULL with *code set after printing why not.
 * may_be_unknown: no rows are fine too. */
static char *finish_info(const App *app, const char *name, const Running *running, bool may_be_unknown, int *code) {
  char *problem = NULL;
  char *rows = run_nix_file_finish(running, NULL, &problem);
  if (rows && (*rows || may_be_unknown)) return rows;
  if (rows) {
    PackageList packages = packages_load(&app->config);
    print_unknown(name, &packages);
    packages_free(&packages);
  } else {
    ui_error("%s", problem);
  }
  *code = rows ? NOTHING : ERROR;
  free(rows);
  free(problem);
  return NULL;
}

/* Adds each store path under the name it is known by, except those of the package that has the
 * paths own (may be NULL). */
static void rows_add_others(Rows *rows, const Installed *installed, const StrList *paths, const StrList *own) {
  StoreName *names = store_names(paths), *own_names = own ? store_names(own) : NULL;
  for (size_t i = 0; i < paths->count; i++) {
    const char *path = paths->items[i];
    StoreName name = names[i];
    /* Without a version, the same name does not mean that it is the same package. */
    bool is_own = own && (list_has(own, path) || (*name.version && strcmp(name.pname, own_names->pname) == 0 &&
                                                  strcmp(name.version, own_names->version) == 0));
    const Package *package = installed_owner(installed, path);
    Row *row = NULL;
    if (package && !is_own) row = rows_add(rows, package->pname, package->version, package->hidden ? "" : IN_PROFILE);
    else if (!is_own && !is_part_of_profile(installed, path)) row = rows_add(rows, name.pname, name.version, "");
    if (row) list_add(&row->outputs, *name.output ? name.output : "out");
  }
  store_names_free(names, paths->count);
  if (own) store_names_free(own_names, own->count);
}

/* Nix's name for a package, split as in a store path: "python3.14-requests", not "requests". */
static StoreName parse_full_name(const char *full_name) {
  char *store_path = str_format("%032d-%s", 0, full_name);
  StoreName name = store_name_parse(store_path);
  free(store_path);
  return name;
}

/* The full name of a package that info.nix was asked about, or NULL. Prints nothing. */
static char *finish_full_name(const Running *info) {
  char *problem = NULL, *full_name = NULL;
  char *rows = run_nix_file_finish(info, NULL, &problem), *rest = rows;
  for (char *row; !full_name && (row = str_next(&rest, '\n'));) {
    const char *field = str_next(&row, '\t');
    if (row && strcmp(field, "fullname") == 0) full_name = str_copy(row);
  }
  free(rows);
  free(problem);
  return full_name;
}

/* The pname in the store of a package that info.nix was asked about, else the name itself. */
static char *finish_pname(const Running *info, const char *name) {
  char *full_name = finish_full_name(info);
  if (!full_name) return str_copy(name);
  StoreName parsed = parse_full_name(full_name);
  char *pname = str_copy(parsed.pname);
  store_name_free(&parsed);
  free(full_name);
  return pname;
}

/* Asks for everything the profiles need, for find_users. */
static Running start_requisites(const Installed *installed) {
  return installed->failed ? (Running){0} : store_query_start("--requisites", &installed->profiles);
}

/* Adds the packages in the active profiles, and their dependencies, that need this one.
 * requisites: from start_requisites. version may be NULL: any.
 * versions gets all versions of it that are there. */
static bool find_users(const Installed *installed, const Running *requisites, const char *pname, const char *version,
                       Rows *rows, StrList *versions) {
  StrList closure = {0}, candidates = {0}, targets = {0}, referrers = {0}, users = {0};
  bool succeeded = store_query_finish(requisites, &closure);
  list_sort(&closure);
  /* Every output counts, also those that are only a dependency. */
  for (size_t i = 0; i < closure.count; i++) {
    StoreName name = store_name_parse(closure.items[i]);
    if (strncmp(name.pname, pname, strlen(pname)) == 0) list_add(&candidates, closure.items[i]);
    store_name_free(&name);
  }
  StoreName *names = store_names(&candidates);
  for (size_t i = 0; i < candidates.count; i++) {
    if (strcmp(names[i].pname, pname) != 0) continue;
    if (!version || strcmp(names[i].version, version) == 0) list_add(&targets, candidates.items[i]);
    if (!list_has(versions, names[i].version)) list_add(versions, names[i].version);
  }
  store_names_free(names, candidates.count);
  succeeded = succeeded && store_query("--referrers", &targets, &referrers);
  for (size_t i = 0; i < referrers.count; i++)
    if (list_has_sorted(&closure, referrers.items[i]) && !list_has_sorted(&targets, referrers.items[i]))
      list_add(&users, referrers.items[i]);
  rows_add_others(rows, installed, &users, NULL);
  list_free(&users);
  list_free(&referrers);
  list_free(&targets);
  list_free(&candidates);
  list_free(&closure);
  return succeeded;
}

/* Adds the names of the files in a folder of the package, without hidden ones such as
 * .firefox-wrapped. suffix may be NULL. */
static StrList files_in(const Package *package, const char *folder, const char *suffix) {
  StrList files = {0};
  for (size_t i = 0; i < package->paths.count; i++) {
    char *path = str_format("%s/%s", package->paths.items[i], folder);
    DIR *entries = opendir(path);
    for (struct dirent *entry; entries && (entry = readdir(entries));) {
      const char *end = strrchr(entry->d_name, '.');
      bool wanted = *entry->d_name != '.' && (!suffix || (end && strcmp(end, suffix) == 0));
      if (wanted && !list_has(&files, entry->d_name)) list_add(&files, entry->d_name);
    }
    if (entries) closedir(entries);
    free(path);
  }
  list_sort(&files);
  return files;
}

/* The store paths of a package, from info.nix. to_install gets those of the outputs that a
 * profile would have, and may be NULL. */
static StrList query_paths(const App *app, const char *name, StrList *to_install, int *code) {
  StrList paths = {0};
  Running running = start_info(app, name, true);
  char *rows = finish_info(app, name, &running, false, code), *rest = rows;
  for (char *row; (row = str_next(&rest, '\n'));) {
    const char *field = str_next(&row, '\t');
    if (row && strcmp(field, "path") == 0) list_add(&paths, row);
    if (row && to_install && strcmp(field, "install") == 0) list_add(to_install, row);
  }
  free(rows);
  return paths;
}

/* The installed package with this attribute. full_name is its name and version in Nix. */
static const Package *find_exact(const App *app, const Installed *installed, const char *name, const char *full_name,
                                 int *code) {
  const Package *package = installed_find(installed, name, NULL);
  if (package && strcmp(package->attribute ? package->attribute : package->pname, name) == 0) return package;
  /* It may be installed under another attribute, such as util-linux for utillinux. */
  bool possible = false;
  for (size_t i = 0; !possible && i < installed->count; i++) {
    const Package *other = &installed->items[i];
    char *other_name = str_format("%s%s%s", other->pname, *other->version ? "-" : "", other->version);
    possible = strcmp(other_name, full_name) == 0;
    free(other_name);
  }
  if (!possible) return NULL;
  StrList paths = query_paths(app, name, NULL, code);
  package = NULL;
  for (size_t i = 0; !package && i < paths.count; i++) package = installed_owner(installed, paths.items[i]);
  list_free(&paths);
  return package;
}

static void add_field(Table *table, const char *name, const char *value) {
  table_add(table, (const char *[]){name, value}, NULL);
}

/* Adds a field with several values. When piped, each has a row; on a terminal they are
 * joined, and if there are more than limit (0: no limit) the last says which command
 * shows them all. */
static void add_values(Table *table, const App *app, const char *field, const StrList *values, size_t limit,
                       const char *command) {
  if (!app->ui.terminal) {
    for (size_t i = 0; i < values->count; i++) add_field(table, field, values->items[i]);
    return;
  }
  enum { LABEL_WIDTH = 25, LEAST_WIDTH = 30 };
  size_t width = (size_t)(app->ui.width > LABEL_WIDTH + LEAST_WIDTH ? app->ui.width - LABEL_WIDTH : LEAST_WIDTH);
  size_t count = limit && values->count > limit ? limit : values->count;
  char *line = str_copy("");
  for (size_t i = 0; i < count; i++) {
    const char *comma = i + 1 < values->count ? "," : "";
    if (*line && (size_t)(ui_width(line) + 1 + ui_width(values->items[i]) + ui_width(comma)) > width) {
      add_field(table, field, line);
      field = "";
      *line = '\0';
    }
    char *longer = str_format("%s%s%s%s", line, *line ? " " : "", values->items[i], comma);
    free(line);
    line = longer;
  }
  if (*line) add_field(table, field, line);
  free(line);
  if (count == values->count) return;
  char *more = str_format("%zu more; see: %s", values->count - count, command);
  add_field(table, "", more);
  free(more);
}

/* Adds rows as "name version" values, and frees them. command shows them all if there are many;
 * NULL: there is none, so all are shown. */
static void add_row_values(Table *table, const App *app, const char *field, Rows *rows, const char *command,
                           const char *name) {
  enum { MOST_ON_TERMINAL = 20 };
  rows_merge(rows);
  StrList values = {0};
  for (size_t i = 0; i < rows->count; i++) {
    Row *row = &rows->items[i];
    char *version = version_with_outputs(row), *dimmed = ui_dim(&app->ui, version);
    char *value = str_format("%s%s%s", row->name, *version ? " " : "", dimmed);
    free(version);
    free(dimmed);
    list_add(&values, value);
    free(value);
  }
  char *full_command = command ? str_format("n$ %s %s", command, name) : NULL;
  add_values(table, app, field, &values, command ? MOST_ON_TERMINAL : 0, full_command);
  free(full_command);
  list_free(&values);
  rows_free(rows);
}

/* Whether another package's copy of one of its commands or desktop entries is used. */
static bool has_hidden_files(const Installed *installed, const Package *package) {
  static const char *const folders[] = {"bin", DESKTOP_FOLDER}, *const suffixes[] = {NULL, DESKTOP_SUFFIX};
  StrList profiles = profiles_by_use(installed);
  bool hidden = package->hidden;
  for (int i = 0; i < 2; i++) {
    StrList files = files_in(package, folders[i], suffixes[i]);
    for (size_t j = 0; j < files.count && !hidden; j++) {
      char *file = str_format("%s/%s", folders[i], files.items[j]);
      const Package *provider = find_provider(installed, &profiles, file);
      hidden = provider && provider != package;
      free(file);
    }
    list_free(&files);
  }
  list_free(&profiles);
  return hidden;
}

/* Adds the package's files in a folder; those that another package's copy hides are apart. */
static void add_files(Table *table, const App *app, const Installed *installed, const Package *package,
                      const char *folder, const char *suffix, const char *field, StrList *users) {
  StrList profiles = profiles_by_use(installed), files = files_in(package, folder, suffix);
  StrList used = {0}, hidden = {0};
  for (size_t i = 0; i < files.count; i++) {
    char *file = str_format("%s/%s", folder, files.items[i]);
    const Package *provider = find_provider(installed, &profiles, file);
    list_add(provider && provider != package ? &hidden : &used, files.items[i]);
    if (provider && !list_has(users, provider->paths.items[0])) list_add(users, provider->paths.items[0]);
    free(file);
  }
  char *hidden_field = str_format("hidden %s", field);
  add_values(table, app, field, &used, 0, NULL);
  add_values(table, app, hidden_field, &hidden, 0, NULL);
  free(hidden_field);
  list_free(&hidden);
  list_free(&used);
  list_free(&files);
  list_free(&profiles);
}

static void add_size(Table *table, const App *app, const char *field, long long bytes) {
  char *size = app->ui.terminal ? ui_size(bytes) : str_format("%lld", bytes);
  add_field(table, field, size);
  free(size);
}

/* What only an installed package has: files, other versions, store paths and dependencies. */
static bool add_installed_fields(Table *table, const App *app, const Installed *installed, const Package *package,
                                 const char *name) {
  StrList providers = {0}; /* of its files: this package, or those that hide it */
  add_files(table, app, installed, package, "bin", NULL, "binaries", &providers);
  add_files(table, app, installed, package, DESKTOP_FOLDER, DESKTOP_SUFFIX, "desktop entries", &providers);
  for (size_t i = 0; i < installed->count; i++) {
    const Package *other = &installed->items[i];
    if (other == package || strcmp(other->pname, package->pname) != 0) continue;
    const char *field = list_has(&providers, other->paths.items[0]) ? "version in use"
                      : has_hidden_files(installed, other) ? "hidden version" : "other version";
    add_field(table, field, other->version);
  }
  list_free(&providers);

  for (size_t i = 0; i < package->paths.count; i++) add_field(table, "path", package->paths.items[i]);
  add_size(table, app, "size", package->size);
  StrList closure = {0}, sizes = {0}, needed = {0};
  bool succeeded = store_query("--requisites", &package->paths, &closure) && store_query("--size", &closure, &sizes) &&
                   store_query("--references", &package->paths, &needed);
  if (succeeded) {
    long long total = 0;
    for (size_t i = 0; i < sizes.count; i++) total += atoll(sizes.items[i]);
    add_size(table, app, "with dependencies", total);
    Rows rows = {0};
    rows_add_others(&rows, installed, &needed, &package->paths);
    add_row_values(table, app, "depends on", &rows, "deps", name);
  }
  list_free(&closure);
  list_free(&sizes);
  list_free(&needed);
  return succeeded;
}

/* The installed package with this attribute, if it has another name in the store: that of
 * python3Packages.requests is "python3.14-requests". */
static const Package *find_by_full_name(const App *app, const Installed *installed, const char *name) {
  Running info = start_info(app, name, false);
  char *full_name = finish_full_name(&info);
  int code = FOUND;
  const Package *package = full_name ? find_exact(app, installed, name, full_name, &code) : NULL;
  free(full_name);
  return package;
}

/* Adds the versions that are in the store only because other packages need them. */
static void add_other_versions(Table *table, const App *app, const Installed *installed, const char *pname,
                               StrList *versions) {
  StrList others = {0};
  list_sort(versions);
  for (size_t i = 0; i < versions->count; i++) {
    bool in_profile = false;
    for (size_t j = 0; j < installed->count && !in_profile; j++) {
      const Package *package = &installed->items[j];
      in_profile = !package->hidden && strcmp(package->pname, pname) == 0 &&
                   strcmp(package->version, versions->items[i]) == 0;
    }
    if (!in_profile && *versions->items[i]) list_add(&others, versions->items[i]);
  }
  add_values(table, app, "non-profile versions", &others, 0, NULL);
  list_free(&others);
}

int command_info(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  int code = FOUND;
  Installed installed = load_installed(app);
  /* These two take the longest, so they run at the same time. */
  Running info = start_info(app, name, false);
  Running requisites = start_requisites(&installed);
  find_attributes(app, &installed);
  /* list may show it under a name that is not an attribute: "kate" for kdePackages.kate. */
  const Package *listed = installed_find(&installed, name, NULL), *package = NULL;
  char *rows = finish_info(app, name, &info, listed != NULL, &code), *rest;
  if (rows && !*rows) {
    package = listed;
    if (package->attribute && strcmp(package->attribute, name) != 0) {
      free(rows);
      info = start_info(app, package->attribute, false);
      rows = finish_info(app, package->attribute, &info, true, &code);
      if (rows && *rows) name = package->attribute;
    }
  }
  bool described_by_nix = rows && *rows;
  rest = rows;
  if (!rows) {
    if (requisites.child) {
      RunResult unused = run_finish(&requisites, NULL);
      run_result_free(&unused);
    }
    installed_free(&installed);
    return code;
  }

  Table *table = table_new(2);
  Rows build = {0};
  const char *version = "", *full_name = "";
  add_field(table, "name", name);
  for (char *row; (row = str_next(&rest, '\n'));) {
    const char *field = str_next(&row, '\t');
    if (!row) continue;
    if (strcmp(field, "version") == 0) version = row;
    if (strcmp(field, "build") == 0) {
      const char *tool = str_next(&row, '\t');
      rows_add(&build, tool, row ? row : "", "");
      continue;
    }
    if (strcmp(field, "fullname") == 0) full_name = row;
    else if (strcmp(field, "path") != 0 && strcmp(field, "install") != 0) add_field(table, field, row);
  }
  if (described_by_nix) {
    const char *input_end = strchr(name, '#');
    char *from = input_end ? str_format("flake input %.*s", (int)(input_end - name), name) : str_copy("nixpkgs");
    add_field(table, "from", from);
    free(from);
  } else {
    version = package->version;
    if (*version) add_field(table, "version", version);
    bool is_nixpkgs = strcmp(package->input, "nixpkgs") == 0;
    char *from = str_format("%s%s", is_nixpkgs ? "" : "flake input ", package->input);
    if (*package->input) add_field(table, "from", from);
    free(from);
  }

  if (!package) package = find_exact(app, &installed, name, full_name, &code);
  Mark mark = package ? package->mark : MARK_UNKNOWN;
  Rows users = {0};
  StrList versions = {0};
  StoreName described = parse_full_name(full_name);
  const char *pname = package ? package->pname : described.pname;
  if (!find_users(&installed, &requisites, pname, package ? package->version : described.version, &users, &versions))
    code = ERROR;
  if (!installed.failed)
    add_field(table, "installed", mark == MARK_MANUAL ? "yes, manual" : mark == MARK_AUTOMATIC ? "yes, automatic"
                                  : package ? "yes" : list_has(&versions, described.version) ? "no, non-profile dependency" : "no");
  /* The version in the name can be longer: glibc 2.44 is "glibc-2.44-79". */
  if (package && strcmp(package->version, version) != 0 && strcmp(package->version, described.version) != 0)
    add_field(table, "installed version", package->version);
  add_other_versions(table, app, &installed, pname, &versions);
  list_free(&versions);
  store_name_free(&described);
  if (package && !add_installed_fields(table, app, &installed, package, name)) code = ERROR;
  add_row_values(table, app, "build dependencies", &build, NULL, name);
  add_row_values(table, app, "dependents", &users, "deps-on", name);
  table_print(table, &app->ui);
  if (!package && listed && listed->attribute)
    ui_hint(&app->ui, "The installed %s is another package: %s", listed->pname, listed->attribute);
  installed_free(&installed);
  free(rows);
  return code;
}

/* What a package that is not installed under this name needs. Asks the binary cache, unless it
 * is installed under another name. */
static int query_other(const App *app, const Installed *installed, const char *name, StrList *paths, StrList *needed) {
  int code = FOUND;
  StrList to_install = {0};
  *paths = query_paths(app, name, &to_install, &code);
  if (code != FOUND) return code;
  for (size_t i = 0; i < paths->count; i++) {
    const Package *package = installed_owner(installed, paths->items[i]);
    if (!package) continue;
    list_free(&to_install);
    list_free(paths);
    for (size_t j = 0; j < package->paths.count; j++) list_add(paths, package->paths.items[j]);
    return store_query("--references", paths, needed) ? FOUND : ERROR;
  }
  /* The other outputs, such as dev and debug, need more than the package does when it runs. */
  if (to_install.count) {
    list_free(paths);
    *paths = to_install;
  }
  if (paths->count) return cache_query("--references", paths, name, needed) ? FOUND : ERROR;
  ui_error("%s has no store path on this system", name);
  return ERROR;
}

int command_deps(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  int code = FOUND;
  Installed installed = load_matched(app);
  const Package *package = installed_find(&installed, name, NULL);
  StrList paths = {0}, needed = {0};
  Rows rows = {0};
  for (size_t i = 0; package && i < package->paths.count; i++) list_add(&paths, package->paths.items[i]);

  if (installed.failed) code = ERROR;
  else if (package) code = store_query("--references", &paths, &needed) ? FOUND : ERROR;
  else code = query_other(app, &installed, name, &paths, &needed);

  if (code == FOUND) {
    rows_add_others(&rows, &installed, &needed, &paths);
    if (rows.count == 0) {
      ui_error("%s needs no other packages", name);
      code = NOTHING;
    }
  }
  rows_print(&rows, app);
  list_free(&needed);
  list_free(&paths);
  installed_free(&installed);
  return code;
}

int command_deps_on(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  Installed installed = load_matched(app);
  const Package *package = installed_find(&installed, name, NULL);
  Rows rows = {0};
  StrList versions = {0};
  Running requisites = start_requisites(&installed);
  Running info = package ? (Running){0} : start_info(app, name, false); /* meanwhile */
  char *pname = package ? str_copy(package->pname) : finish_pname(&info, name);
  bool succeeded = find_users(&installed, &requisites, pname, package ? package->version : NULL, &rows, &versions) &&
                   !installed.failed;

  int code = !succeeded ? ERROR : rows.count ? FOUND : NOTHING;
  if (code == NOTHING && (versions.count || package)) ui_error("no installed package needs %s", name);
  else if (code == NOTHING) ui_error("nothing installed contains \"%s\"", name);
  rows_print(&rows, app);
  free(pname);
  list_free(&versions);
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
  if (nixpkgs) ui_hint(&app->ui, "To read its packages, run: n$ search --update");
  config_free(&config);
  return FOUND;
}
