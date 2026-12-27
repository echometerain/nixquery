#include "profiles.h"

#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "run.h"
#include "store_path.h"
#include "ui.h"

/* In order of preference. NIXQUERY_PROFILES, for tests, replaces these paths. */
enum { PROFILE_COUNT = 5 };
static const Origin origins[PROFILE_COUNT] = {FROM_SYSTEM, FROM_SYSTEM, FROM_USER, FROM_USER, FROM_DEFAULT};

static StrList profile_links(void) {
  StrList links = {0};
  const char *replacement = getenv("NIXQUERY_PROFILES");
  if (replacement) {
    char *copy = str_copy(replacement), *rest = copy;
    for (char *link; (link = str_next(&rest, ':'));) list_add(&links, link);
    free(copy);
    return links;
  }
  char *user = user_name();
  char *per_user = str_format("/etc/profiles/per-user/%s", user);
  char *home = user_folder("", ".nix-profile");
  char *state = user_folder("XDG_STATE_HOME", ".local/state");
  char *state_profile = str_format("%s/nix/profile", state);
  list_add(&links, "/run/current-system/sw");
  list_add(&links, per_user);
  list_add(&links, home);
  list_add(&links, state_profile);
  list_add(&links, "/nix/var/nix/profiles/default");
  free(user);
  free(per_user);
  free(home);
  free(state);
  free(state_profile);
  return links;
}

static void add_lines(StrList *list, char *text) {
  for (char *line; (line = str_next(&text, '\n'));)
    if (*line) list_add(list, line);
}

static bool query(const char *store, const char *option, const StrList *paths, StrList *result) {
  if (paths->count == 0) return true;
  char **argv = mem_resize(NULL, paths->count + 6, sizeof *argv);
  size_t count = 0;
  argv[count++] = "nix-store";
  if (store) {
    argv[count++] = "--store";
    argv[count++] = (char *)store;
  }
  argv[count++] = "-q";
  argv[count++] = (char *)option;
  memcpy(argv + count, paths->items, paths->count * sizeof *argv);
  argv[count + paths->count] = NULL;
  RunResult answer = run(argv);
  free(argv);
  bool succeeded = answer.status == 0;
  if (succeeded) {
    add_lines(result, answer.out);
  } else {
    char *reason = run_nix_error(&answer);
    ui_error("%s", reason);
    free(reason);
  }
  run_result_free(&answer);
  return succeeded;
}

bool store_query(const char *option, const StrList *paths, StrList *result) {
  return query(NULL, option, paths, result);
}

bool cache_query(const char *option, const StrList *paths, StrList *result) {
  return query("https://cache.nixos.org", option, paths, result);
}

static bool db_has(Db *db, const char *kind, const char *name) {
  char *key = str_format("%s:%s", kind, name);
  char *value = db ? db_get(db, key) : NULL;
  bool found = value != NULL;
  free(value);
  free(key);
  return found;
}

static Mark find_mark(Db *db, Origin origin, const char *path, const char *pname) {
  if (origin == FROM_USER) return MARK_MANUAL;
  if (origin == FROM_DEFAULT) return MARK_AUTOMATIC;
  if (db_has(db, "manual", path) || db_has(db, "manual", pname)) return MARK_MANUAL;
  return db_has(db, "known", origin == FROM_HOME_MANAGER ? "home" : "system") ? MARK_AUTOMATIC : MARK_UNKNOWN;
}

/* Whether path is another output of package, rather than another build of it. */
static bool is_other_output(const Package *package, const StoreName *name) {
  if (strcmp(package->pname, name->pname) != 0 || strcmp(package->version, name->version) != 0) return false;
  bool other = true;
  for (size_t i = 0; i < package->paths.count; i++) {
    StoreName have = store_name_parse(package->paths.items[i]);
    if (strcmp(have.output, name->output) == 0) other = false;
    store_name_free(&have);
  }
  return other;
}

/* first: where the packages of the current profile start. */
static void add_path(Installed *installed, size_t first, Db *db, Origin origin, const char *path) {
  StoreName name = store_name_parse(path);
  Mark mark = find_mark(db, origin, path, name.pname);
  Package *package = (Package *)installed_owner(installed, path);
  bool known = package != NULL;
  for (size_t i = first; !package && i < installed->count; i++)
    if (is_other_output(&installed->items[i], &name)) package = &installed->items[i];

  if (!package) {
    installed->items = mem_resize(installed->items, installed->count + 1, sizeof *installed->items);
    package = &installed->items[installed->count++];
    *package = (Package){
      .name = str_copy(name.pname),
      .pname = str_copy(name.pname),
      .version = str_copy(name.version),
      .origin = origin,
      .mark = mark,
    };
  }
  if (mark == MARK_MANUAL) package->mark = MARK_MANUAL;
  store_name_free(&name);
  if (known) return;

  list_add(&package->paths, path);
  char *key = str_format("path:%s", path);
  char *attribute = db ? db_get(db, key) : NULL;
  free(key);
  if (!attribute) return;
  free(package->name);
  package->name = attribute;
}

static bool ends_with(const char *text, const char *end) {
  size_t length = strlen(text), end_length = strlen(end);
  return length >= end_length && strcmp(text + length - end_length, end) == 0;
}

static bool is_home_manager(const char *path) {
  return ends_with(path, "-home-manager-path");
}

static bool is_generated(const char *path) {
  return ends_with(path, "-env-manifest.nix") || ends_with(path, "-user-environment") ||
         ends_with(path, "-manifest.json");
}

bool is_part_of_profile(const Installed *installed, const char *path) {
  return is_generated(path) || is_home_manager(path) || list_has(&installed->profiles, path);
}

static bool add_references(Installed *installed, size_t first, Db *db, Origin origin, const char *profile) {
  StrList references = {0};
  bool succeeded = store_query("--references", &(StrList){(char *[]){(char *)profile}, 1}, &references);
  list_sort(&references);
  for (size_t i = 0; succeeded && i < references.count; i++) {
    const char *path = references.items[i];
    if (strcmp(path, profile) == 0 || is_generated(path)) continue;
    if (is_home_manager(path))
      succeeded = add_references(installed, first, db, FROM_HOME_MANAGER, path);
    else
      add_path(installed, first, db, origin, path);
  }
  list_free(&references);
  return succeeded;
}

/* The store paths of the active profiles, each once, and where they come from. */
static StrList active_profiles(Origin from[PROFILE_COUNT]) {
  StrList links = profile_links(), profiles = {0};
  for (size_t i = 0; i < links.count && i < PROFILE_COUNT; i++) {
    char *resolved = realpath(links.items[i], NULL);
    char *profile = resolved ? store_path_root(resolved) : NULL;
    if (profile && !list_has(&profiles, profile)) {
      from[profiles.count] = origins[i];
      list_add(&profiles, profile);
    }
    free(resolved);
    free(profile);
  }
  list_free(&links);
  return profiles;
}

static char *join(const StrList *list) {
  char *text = str_copy("");
  for (size_t i = 0; i < list->count; i++) {
    char *longer = str_format("%s%s%s", text, i ? ":" : "", list->items[i]);
    free(text);
    text = longer;
  }
  return text;
}

char *profiles_identity(void) {
  Origin from[PROFILE_COUNT];
  StrList profiles = active_profiles(from);
  char *identity = join(&profiles);
  list_free(&profiles);
  return identity;
}

Installed installed_load(Db *db) {
  Origin from[PROFILE_COUNT];
  Installed installed = {.profiles = active_profiles(from)};
  installed.identity = join(&installed.profiles);
  for (size_t i = 0; i < installed.profiles.count && !installed.failed; i++)
    installed.failed = !add_references(&installed, installed.count, db, from[i], installed.profiles.items[i]);
  return installed;
}

void installed_free(Installed *installed) {
  for (size_t i = 0; i < installed->count; i++) {
    Package *package = &installed->items[i];
    free(package->name);
    free(package->pname);
    free(package->version);
    list_free(&package->paths);
  }
  free(installed->items);
  list_free(&installed->profiles);
  free(installed->identity);
  *installed = (Installed){0};
}

const Package *installed_owner(const Installed *installed, const char *store_path) {
  for (size_t i = 0; i < installed->count; i++)
    if (list_has(&installed->items[i].paths, store_path)) return &installed->items[i];
  return NULL;
}

const Package *installed_find(const Installed *installed, const char *name, StrList *others) {
  const Package *best = NULL;
  int best_score = -1;
  /* Equal scores keep the first: packages are in order of profile, then path. */
  for (size_t i = 0; i < installed->count; i++) {
    const Package *package = &installed->items[i];
    bool attribute = strcmp(package->name, name) == 0;
    if (!attribute && strcmp(package->pname, name) != 0) continue;
    int score = 2 * attribute + (package->mark == MARK_MANUAL);
    if (score <= best_score) continue;
    best = package;
    best_score = score;
  }
  for (size_t i = 0; others && i < installed->count; i++) {
    const Package *package = &installed->items[i];
    if (package == best) continue;
    if (strcmp(package->name, name) == 0 || strcmp(package->pname, name) == 0)
      list_add(others, package->paths.items[0]);
  }
  return best;
}
