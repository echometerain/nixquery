#include "commands.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "info.h"
#include "match.h"
#include "providers.h"
#include "rows.h"
#include "run.h"
#include "shared.h"
#include "store_path.h"
#include "update.h"

/* The commands list, path, has and config. For the others, see search.c and info.c. */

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

static bool add_dependencies(Rows *rows, Installed *installed, const char *pattern) {
  StrList paths = {0}, chosen = {0}, sizes = {0};
  Running running = installed_closure_start(installed);
  installed_closure_finish(installed, &running);
  const Closure *closure = &installed->closure;
  bool succeeded = closure->known || store_query("--requisites", &installed->profiles, &paths);
  for (size_t i = 0; i < closure->count; i++) list_add(&paths, closure->items[i].path);
  for (size_t i = 0; i < paths.count; i++) {
    const char *path = paths.items[i];
    if (is_part_of_profile(installed, path) || installed_owner(installed, path)) continue;
    StoreName name = store_name_parse(path);
    if (!pattern || match_pattern(name.pname, pattern)) list_add(&chosen, path);
  }
  Running size_query = closure->known ? (Running){0} : store_query_start("--size", &chosen);
  StoreName *names = store_names(&chosen, closure); /* meanwhile */
  succeeded = store_query_finish(&size_query, &sizes) && succeeded;
  for (size_t i = 0; succeeded && i < chosen.count && (closure->known || i < sizes.count); i++)
    rows_add(rows, names[i].pname, names[i].version, DEPENDENCY)->size =
      closure->known ? closure_find(closure, chosen.items[i])->size : atoll(sizes.items[i]);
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
  if (!order && x->arrangement->by_size) order = (x->row.size > y->row.size) - (x->row.size < y->row.size);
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
  table_heading(table, str_format("%s%s%s: %zu package%s, %s", first->arrangement->by_source ? source : "",
                                  both ? ", " : "", first->arrangement->by_set ? set : "", count,
                                  count == 1 ? "" : "s", ui_size(total)));
}

static void print_list(Rows *rows, const Arrangement *arrangement, const App *app) {
  rows_merge(rows);
  Arranged *items = arena_alloc(rows->count + 1, sizeof *items);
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
    table_add(table, (const char *[]){row->name, ui_dim(&app->ui, row->version), mark, size, row->set ? row->set : "",
                                      row->source ? row->source : "", row->hidden ? "hidden" : ""}, NULL);
  }
  table_print(table, &app->ui);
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
  if (failed) return ERROR;
  if (only_manual && unknown) explain_unknown_marks(app);
  else if (!found && pattern) ui_error("no installed package matches \"%s\"", pattern);
  return found ? FOUND : NOTHING;
}

/* ---- path ---- */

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
  return code;
}

/* ---- has ---- */

static bool has_in_any_output(const Package *package, const char *file) {
  for (size_t i = 0; i < package->paths.count; i++)
    if (has_file(package->paths.items[i], file)) return true;
  return false;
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
    DIR *entries = opendir(str_format("%s/" DESKTOP_FOLDER, profiles->items[i]));
    for (struct dirent *entry; entries && (entry = readdir(entries));) {
      const char *suffix = strrchr(entry->d_name, '.');
      if (!suffix || strcmp(suffix, DESKTOP_SUFFIX) != 0) continue;
      char *file = str_format(DESKTOP_FOLDER "/%s", entry->d_name);
      char *own_name = str_format("%.*s", (int)(suffix - entry->d_name), entry->d_name);
      if (str_contains(own_name, part) && !list_has(&files, file)) list_add(&files, file);
    }
    if (entries) closedir(entries);
  }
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
      const char *file = str_format("%s%s%s", formats[i], name, suffixes[i]);
      if (add_providers(table, &installed, &profiles, file)) found = true;
    }
    StrList files = {0};
    if (!found) files = find_desktop_entries(&profiles, name);
    for (size_t i = 0; i < files.count; i++)
      if (add_providers(table, &installed, &profiles, files.items[i])) found = true;
  }

  table_print(table, &app->ui);
  int code = found ? FOUND : installed.failed ? ERROR : NOTHING;
  if (code == NOTHING) ui_error("no installed package provides \"%s\"", name);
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
    *setting = flake;
  } else {
    ui_error("cannot use %s: %s", flake, run_nix_error(&result));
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
  return FOUND;
}
