#include "info.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>

#include "packages.h"
#include "providers.h"
#include "rows.h"
#include "run.h"
#include "search.h"
#include "shared.h"
#include "store_path.h"

/* The commands info, deps and deps-on. */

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
  return NULL;
}

/* Adds each store path under the name it is known by, except those of the package that has the
 * paths own (may be NULL). */
static void rows_add_others(Rows *rows, const Installed *installed, const StrList *paths, const StrList *own) {
  const Closure *closure = &installed->closure;
  StoreName *names = store_names(paths, closure), *own_names = own ? store_names(own, closure) : NULL;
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
}

/* Nix's name for a package, split as in a store path: "python3.14-requests", not "requests". */
static StoreName parse_full_name(const char *full_name) {
  return store_name_parse(str_format("%032d-%s", 0, full_name));
}

/* The full name of a package that info.nix was asked about, or NULL. Prints nothing. */
static const char *finish_full_name(const Running *info) {
  char *problem = NULL;
  char *rest = run_nix_file_finish(info, NULL, &problem);
  for (char *row; (row = str_next(&rest, '\n'));) {
    const char *field = str_next(&row, '\t');
    if (row && strcmp(field, "fullname") == 0) return row;
  }
  return NULL;
}

/* The pname in the store of a package that info.nix was asked about, else the name itself. */
static const char *finish_pname(const Running *info, const char *name) {
  const char *full_name = finish_full_name(info);
  return full_name ? parse_full_name(full_name).pname : name;
}

/* Waits for a program whose answer is not needed. */
static void discard(const Running *running) {
  if (!running->child) return;
  RunResult unused = run_finish(running, NULL);
  run_result_free(&unused);
}

/* running: from installed_closure_start. Returns nix-store listing all that the profiles need, for
 * find_users, if the closure is not known; else nothing. */
static Running finish_closure(Installed *installed, const Running *running) {
  installed_closure_finish(installed, running);
  return installed->closure.known || installed->failed ? (Running){0}
                                                       : store_query_start("--requisites", &installed->profiles);
}

/* Adds the packages in the active profiles, and their dependencies, that need this one.
 * requisites: from finish_closure. version may be NULL: any.
 * versions gets all versions of it that are there. */
static bool find_users(const Installed *installed, const Running *requisites, const char *pname, const char *version,
                       Rows *rows, StrList *versions) {
  const Closure *closure = &installed->closure;
  StrList paths = {0}, candidates = {0}, targets = {0}, referrers = {0}, users = {0};
  bool succeeded = closure->known || store_query_finish(requisites, &paths);
  for (size_t i = 0; i < closure->count; i++) list_add(&paths, closure->items[i].path);
  list_sort(&paths);
  /* Every output counts, also those that are only a dependency. */
  for (size_t i = 0; i < paths.count; i++) {
    StoreName name = store_name_parse(paths.items[i]);
    if (strncmp(name.pname, pname, strlen(pname)) == 0) list_add(&candidates, paths.items[i]);
  }
  StoreName *names = store_names(&candidates, closure);
  for (size_t i = 0; i < candidates.count; i++) {
    if (strcmp(names[i].pname, pname) != 0) continue;
    if (!version || strcmp(names[i].version, version) == 0) list_add(&targets, candidates.items[i]);
    if (!list_has(versions, names[i].version)) list_add(versions, names[i].version);
  }
  if (closure->known) closure_referrers(closure, &targets, &referrers);
  else succeeded = succeeded && store_query("--referrers", &targets, &referrers);
  for (size_t i = 0; i < referrers.count; i++)
    if (list_has_sorted(&paths, referrers.items[i]) && !list_has_sorted(&targets, referrers.items[i]))
      list_add(&users, referrers.items[i]);
  rows_add_others(rows, installed, &users, NULL);
  return succeeded;
}

/* Adds the names of the files in a folder of the package, without hidden ones such as
 * .firefox-wrapped. suffix may be NULL. */
static StrList files_in(const Package *package, const char *folder, const char *suffix) {
  StrList files = {0};
  for (size_t i = 0; i < package->paths.count; i++) {
    DIR *entries = opendir(str_format("%s/%s", package->paths.items[i], folder));
    for (struct dirent *entry; entries && (entry = readdir(entries));) {
      const char *end = strrchr(entry->d_name, '.');
      bool wanted = *entry->d_name != '.' && (!suffix || (end && strcmp(end, suffix) == 0));
      if (wanted && !list_has(&files, entry->d_name)) list_add(&files, entry->d_name);
    }
    if (entries) closedir(entries);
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
  }
  if (!possible) return NULL;
  StrList paths = query_paths(app, name, NULL, code);
  package = NULL;
  for (size_t i = 0; !package && i < paths.count; i++) package = installed_owner(installed, paths.items[i]);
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
  const char *line = "";
  for (size_t i = 0; i < count; i++) {
    const char *comma = i + 1 < values->count ? "," : "";
    if (*line && (size_t)(ui_width(line) + 1 + ui_width(values->items[i]) + ui_width(comma)) > width) {
      add_field(table, field, line);
      field = "";
      line = "";
    }
    line = str_format("%s%s%s%s", line, *line ? " " : "", values->items[i], comma);
  }
  if (*line) add_field(table, field, line);
  if (count < values->count) add_field(table, "", str_format("%zu more; see: %s", values->count - count, command));
}

/* Adds rows as "name version" values. command shows them all if there are many;
 * NULL: there is none, so all are shown. */
static void add_row_values(Table *table, const App *app, const char *field, Rows *rows, const char *command,
                           const char *name) {
  enum { MOST_ON_TERMINAL = 20 };
  rows_merge(rows);
  StrList values = {0};
  for (size_t i = 0; i < rows->count; i++) {
    Row *row = &rows->items[i];
    const char *version = version_with_outputs(row);
    list_add(&values, str_format("%s%s%s", row->name, *version ? " " : "", ui_dim(&app->ui, version)));
  }
  char *full_command = command ? str_format("n$ %s %s", command, name) : NULL;
  add_values(table, app, field, &values, command ? MOST_ON_TERMINAL : 0, full_command);
}

/* Whether another package's copy of one of its commands or desktop entries is used. */
static bool has_hidden_files(const Installed *installed, const Package *package) {
  static const char *const folders[] = {"bin", DESKTOP_FOLDER}, *const suffixes[] = {NULL, DESKTOP_SUFFIX};
  StrList profiles = profiles_by_use(installed);
  bool hidden = package->hidden;
  for (int i = 0; i < 2; i++) {
    StrList files = files_in(package, folders[i], suffixes[i]);
    for (size_t j = 0; j < files.count && !hidden; j++) {
      const Package *provider = find_provider(installed, &profiles, str_format("%s/%s", folders[i], files.items[j]));
      hidden = provider && provider != package;
    }
  }
  return hidden;
}

/* Adds the package's files in a folder; those that another package's copy hides are apart. */
static void add_files(Table *table, const App *app, const Installed *installed, const Package *package,
                      const char *folder, const char *suffix, const char *field, StrList *users) {
  StrList profiles = profiles_by_use(installed), files = files_in(package, folder, suffix);
  StrList used = {0}, hidden = {0};
  for (size_t i = 0; i < files.count; i++) {
    const Package *provider = find_provider(installed, &profiles, str_format("%s/%s", folder, files.items[i]));
    list_add(provider && provider != package ? &hidden : &used, files.items[i]);
    if (provider && !list_has(users, provider->paths.items[0])) list_add(users, provider->paths.items[0]);
  }
  add_values(table, app, field, &used, 0, NULL);
  add_values(table, app, str_format("hidden %s", field), &hidden, 0, NULL);
}

static void add_size(Table *table, const App *app, const char *field, long long bytes) {
  add_field(table, field, app->ui.terminal ? ui_size(bytes) : str_format("%lld", bytes));
}

/* What an installed package needs: nix-store, if the closure of the profiles does not have it. That
 * is so for a hidden package, which is in no profile. */
typedef struct {
  Running requisites, references;
} PackageNeeds;

static PackageNeeds start_package_needs(const Closure *closure, const Package *package) {
  if (closure_has_all(closure, &package->paths)) return (PackageNeeds){0};
  return (PackageNeeds){
    .requisites = store_query_start("--requisites", &package->paths),
    .references = store_query_start("--references", &package->paths),
  };
}

/* total gets the size of the package with everything it needs, and references what it refers to. */
static bool finish_package_needs(const PackageNeeds *running, const Closure *closure, const Package *package,
                                 long long *total, StrList *references) {
  if (!running->requisites.child) {
    *total = closure_size(closure, &package->paths);
    closure_references(closure, &package->paths, references);
    return true;
  }
  StrList requisites = {0}, sizes = {0};
  if (!store_query_finish(&running->requisites, &requisites)) {
    discard(&running->references);
    return false;
  }
  Running size_query = store_query_start("--size", &requisites);
  if (!store_query_finish(&running->references, references)) {
    discard(&size_query);
    return false;
  }
  bool succeeded = store_query_finish(&size_query, &sizes);
  for (size_t i = 0; i < sizes.count; i++) *total += atoll(sizes.items[i]);
  return succeeded;
}

/* What only an installed package has: files, other versions, store paths and dependencies.
 * running: from start_package_needs. */
static bool add_installed_fields(Table *table, const App *app, const Installed *installed, const Package *package,
                                 const PackageNeeds *running, const char *name) {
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

  for (size_t i = 0; i < package->paths.count; i++) add_field(table, "path", package->paths.items[i]);
  add_size(table, app, "size", package->size);
  StrList needed = {0};
  long long total = 0;
  bool succeeded = finish_package_needs(running, &installed->closure, package, &total, &needed);
  if (succeeded) {
    add_size(table, app, "with dependencies", total);
    Rows rows = {0};
    rows_add_others(&rows, installed, &needed, &package->paths);
    add_row_values(table, app, "depends on", &rows, "deps", name);
  }
  return succeeded;
}

const Package *find_by_full_name(const App *app, const Installed *installed, const char *name) {
  Running info = start_info(app, name, false);
  const char *full_name = finish_full_name(&info);
  int code = FOUND;
  return full_name ? find_exact(app, installed, name, full_name, &code) : NULL;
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
}

/* What is known about the package that info was asked about, before looking in the profiles. */
typedef struct {
  const char *name; /* its attribute, or if Nix does not know it, what list calls it */
  char *rows; /* from info.nix: "" if Nix does not know it, NULL after an error */
  const char *version, *full_name; /* "" if unknown */
  Rows build;
  const Package *listed;  /* what list calls by the name that was asked for, or NULL */
  const Package *package; /* the same, if Nix does not know that name; else NULL */
} Description;

/* info: from start_info for this name. */
static Description read_description(const App *app, const char *name, const Running *info, const Package *listed,
                                    int *code) {
  Description about = {.name = name, .version = "", .full_name = "", .listed = listed};
  about.rows = finish_info(app, name, info, listed != NULL, code);
  if (!about.rows || *about.rows) return about;
  /* list may show it under a name that is not an attribute: "kate" for kdePackages.kate. */
  about.package = listed;
  if (!listed->attribute || strcmp(listed->attribute, name) == 0) return about;
  Running again = start_info(app, listed->attribute, false);
  about.rows = finish_info(app, listed->attribute, &again, true, code);
  if (about.rows && *about.rows) about.name = listed->attribute;
  return about;
}

/* Adds what Nix says about the package, and notes its version, full name and build dependencies. */
static void add_description(Table *table, Description *about) {
  bool described_by_nix = *about->rows != '\0';
  add_field(table, "name", about->name);
  for (char *row, *rest = about->rows; (row = str_next(&rest, '\n'));) {
    const char *field = str_next(&row, '\t');
    if (!row) continue;
    if (strcmp(field, "version") == 0) about->version = row;
    if (strcmp(field, "build") == 0) {
      const char *tool = str_next(&row, '\t');
      rows_add(&about->build, tool, row ? row : "", "");
      continue;
    }
    if (strcmp(field, "fullname") == 0) about->full_name = row;
    else if (strcmp(field, "path") != 0 && strcmp(field, "install") != 0) add_field(table, field, row);
  }
  if (described_by_nix) {
    const char *input_end = strchr(about->name, '#');
    add_field(table, "from", input_end ? str_format("flake input %.*s", (int)(input_end - about->name), about->name)
                                       : "nixpkgs");
    return;
  }
  const char *input = about->package->input;
  about->version = about->package->version;
  if (*about->version) add_field(table, "version", about->version);
  if (*input) add_field(table, "from", str_format("%s%s", strcmp(input, "nixpkgs") == 0 ? "" : "flake input ", input));
}

/* Adds whether the package is installed, and in which versions. users gets what needs it.
 * package: the installed one, or NULL. requisites: from finish_closure. */
static bool add_status(Table *table, const App *app, const Installed *installed, const Package *package,
                       const Description *about, const Running *requisites, Rows *users) {
  StrList versions = {0};
  StoreName described = parse_full_name(about->full_name);
  const char *pname = package ? package->pname : described.pname;
  bool succeeded = find_users(installed, requisites, pname, package ? package->version : described.version, users,
                              &versions);
  const char *status = list_has(&versions, described.version) ? "no, non-profile dependency" : "no";
  if (package)
    status = package->mark == MARK_MANUAL ? "yes, manual" : package->mark == MARK_AUTOMATIC ? "yes, automatic" : "yes";
  if (!installed->failed) add_field(table, "installed", status);
  /* The version in the name can be longer: glibc 2.44 is "glibc-2.44-79". */
  if (package && strcmp(package->version, about->version) != 0 && strcmp(package->version, described.version) != 0)
    add_field(table, "installed version", package->version);
  add_other_versions(table, app, installed, pname, &versions);
  return succeeded;
}

int command_info(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  int code = FOUND;
  Installed installed = load_installed(app);
  /* These two take the longest, so they run at the same time. */
  Running info = start_info(app, name, false);
  Running closure = installed_closure_start(&installed);
  find_attributes(app, &installed);
  Running requisites = finish_closure(&installed, &closure);
  Description about = read_description(app, name, &info, installed_find(&installed, name, NULL), &code);
  if (!about.rows) {
    discard(&requisites);
    return code;
  }

  Table *table = table_new(2);
  add_description(table, &about);
  const Package *package = about.package ? about.package
                         : find_exact(app, &installed, about.name, about.full_name, &code);
  Rows users = {0};
  PackageNeeds package_needs = {0};
  if (package) package_needs = start_package_needs(&installed.closure, package); /* meanwhile */
  if (!add_status(table, app, &installed, package, &about, &requisites, &users)) code = ERROR;
  if (package && !add_installed_fields(table, app, &installed, package, &package_needs, about.name)) code = ERROR;
  add_row_values(table, app, "build dependencies", &about.build, NULL, about.name);
  add_row_values(table, app, "dependents", &users, "deps-on", about.name);
  table_print(table, &app->ui);
  if (!package && about.listed && about.listed->attribute)
    ui_hint(&app->ui, "The installed %s is another package: %s", about.listed->pname, about.listed->attribute);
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
    *paths = (StrList){0};
    for (size_t j = 0; j < package->paths.count; j++) list_add(paths, package->paths.items[j]);
    return store_query("--references", paths, needed) ? FOUND : ERROR;
  }
  /* The other outputs, such as dev and debug, need more than the package does when it runs. */
  if (to_install.count) *paths = to_install;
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
  rows_print(&rows, &app->ui);
  return code;
}

int command_deps_on(const App *app, int argc, char **argv) {
  const char *name = only_argument(argc, argv, "package");
  if (!name) return ERROR;
  Installed installed = load_matched(app);
  const Package *package = installed_find(&installed, name, NULL);
  Rows rows = {0};
  StrList versions = {0};
  Running closure = installed_closure_start(&installed);
  Running info = package ? (Running){0} : start_info(app, name, false); /* meanwhile */
  Running requisites = finish_closure(&installed, &closure);
  const char *pname = package ? package->pname : finish_pname(&info, name);
  bool succeeded = find_users(&installed, &requisites, pname, package ? package->version : NULL, &rows, &versions) &&
                   !installed.failed;

  int code = !succeeded ? ERROR : rows.count ? FOUND : NOTHING;
  if (code == NOTHING && (versions.count || package)) ui_error("no installed package needs %s", name);
  else if (code == NOTHING) ui_error("nothing installed contains \"%s\"", name);
  rows_print(&rows, &app->ui);
  return code;
}
