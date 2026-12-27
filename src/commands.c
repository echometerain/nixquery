#include "commands.h"

#include <dirent.h>
#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
  else ui_error("%s: %s could not be read by the last update; run: n$", problem, app->config.flake);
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
