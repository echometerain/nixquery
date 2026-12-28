#include "profiles.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <yyjson.h>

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
    char *rest = str_copy(replacement);
    for (char *link; (link = str_next(&rest, ':'));) list_add(&links, link);
    return links;
  }
  list_add(&links, "/run/current-system/sw");
  list_add(&links, str_format("/etc/profiles/per-user/%s", user_name()));
  list_add(&links, user_folder("", ".nix-profile"));
  list_add(&links, str_format("%s/nix/profile", user_folder("XDG_STATE_HOME", ".local/state")));
  list_add(&links, "/nix/var/nix/profiles/default");
  return links;
}

static void add_lines(StrList *list, char *text) {
  for (char *line; (line = str_next(&text, '\n'));)
    if (*line) list_add(list, line);
}

static Running query_start(const char *store, const char *option, const StrList *paths) {
  if (paths->count == 0) return (Running){0}; /* nothing to ask */
  char **argv = arena_alloc(paths->count + 6, sizeof *argv);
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
  return run_start(argv);
}

/* name: of the package that the binary cache was asked about, or NULL. */
static bool finish_query(const Running *running, const char *name, StrList *result) {
  if (!running->child) return true;
  RunResult answer = run_finish(running, NULL);
  bool succeeded = answer.status == 0;
  if (succeeded) {
    add_lines(result, answer.out);
  } else {
    const char *reason = run_nix_error(&answer);
    if (name && str_contains(reason, "is not valid"))
      ui_error("cache.nixos.org does not have %s, so what it needs is not known", name);
    else
      ui_error("%s", reason);
  }
  run_result_free(&answer);
  return succeeded;
}

bool store_query_finish(const Running *running, StrList *result) {
  return finish_query(running, NULL, result);
}

Running store_query_start(const char *option, const StrList *paths) {
  return query_start(NULL, option, paths);
}

bool store_query(const char *option, const StrList *paths, StrList *result) {
  Running running = store_query_start(option, paths);
  return store_query_finish(&running, result);
}

bool cache_query(const char *option, const StrList *paths, const char *name, StrList *result) {
  Running running = query_start("https://cache.nixos.org", option, paths);
  return finish_query(&running, name, result);
}

StoreName *store_names(const StrList *paths, const Closure *closure) {
  StoreName *names = arena_alloc(paths->count, sizeof *names);
  StrList unsure = {0}, derivers = {0};
  for (size_t i = 0; i < paths->count; i++) {
    names[i] = store_name_parse(paths->items[i]);
    if (!store_name_ambiguous(paths->items[i])) continue;
    const StorePath *found = closure_find(closure, paths->items[i]);
    if (found) store_name_from_deriver(found->path, found->deriver, &names[i]);
    else list_add(&unsure, paths->items[i]);
  }
  if (unsure.count) {
    /* Fails for paths that are not in the store. Then what the names themselves say must do. */
    Running running = store_query_start("--deriver", &unsure);
    RunResult answer = run_finish(&running, NULL);
    if (answer.status == 0) add_lines(&derivers, answer.out);
    run_result_free(&answer);
  }
  bool known = derivers.count == unsure.count; /* one each, in the same order */
  for (size_t i = 0, next = 0; known && next < unsure.count; i++)
    if (strcmp(paths->items[i], unsure.items[next]) == 0)
      store_name_from_deriver(paths->items[i], derivers.items[next++], &names[i]);
  return names;
}

/* Splits paths into those that the closure has, and others. */
static void split_paths(const Closure *closure, const StrList *paths, StrList *inside, StrList *outside) {
  for (size_t i = 0; i < paths->count; i++)
    list_add(closure_find(closure, paths->items[i]) ? inside : outside, paths->items[i]);
}

/* What the paths refer to. Asks nix-store about those that the closure does not have. */
static bool find_references(const Closure *closure, const StrList *paths, StrList *result) {
  StrList inside = {0}, outside = {0}, others = {0};
  split_paths(closure, paths, &inside, &outside);
  closure_references(closure, &inside, result);
  bool succeeded = store_query("--references", &outside, &others);
  list_sort(result);
  StrList known = *result;
  for (size_t i = 0; i < others.count; i++)
    if (!list_has_sorted(&known, others.items[i])) list_add(result, others.items[i]);
  return succeeded;
}

/* Sets sizes, one for each path. Asks nix-store about those that the closure does not have. */
static bool find_sizes(const Closure *closure, const StrList *paths, long long *sizes) {
  StrList inside = {0}, outside = {0}, answers = {0};
  split_paths(closure, paths, &inside, &outside);
  /* One answer for each, in the same order. */
  if (!store_query("--size", &outside, &answers) || answers.count != outside.count) return false;
  for (size_t i = 0, next = 0; i < paths->count; i++) {
    const StorePath *found = closure_find(closure, paths->items[i]);
    sizes[i] = found ? found->size : atoll(answers.items[next++]);
  }
  return true;
}

static Mark find_mark(const Known *known, Origin origin, const char *name, const char *pname) {
  if (origin == FROM_USER) return MARK_MANUAL;
  if (origin == FROM_DEFAULT) return MARK_AUTOMATIC;
  if (list_has_sorted(&known->manual, name) || list_has_sorted(&known->manual, pname)) return MARK_MANUAL;
  return (origin == FROM_HOME_MANAGER ? known->home : known->system) ? MARK_AUTOMATIC : MARK_UNKNOWN;
}

/* Whether path is another output of package, rather than another build of it. */
static bool is_other_output(const Package *package, const StoreName *name) {
  if (strcmp(package->pname, name->pname) != 0 || strcmp(package->version, name->version) != 0) return false;
  bool other = true;
  for (size_t i = 0; i < package->paths.count; i++)
    if (strcmp(store_output(package->paths.items[i], name->pname, name->version), name->output) == 0) other = false;
  return other;
}

/* What "nix profile" noted down about the packages in a profile, as sources. */
static StrList read_manifest(const char *profile) {
  StrList sources = {0};
  FILE *file = fopen(str_format("%s/manifest.json", profile), "r");
  if (!file) return sources;
  Buffer buffer = {0};
  char chunk[4096];
  for (size_t count; (count = fread(chunk, 1, sizeof chunk, file)) > 0;) buffer_add(&buffer, chunk, count);
  fclose(file);
  char *text = buffer_text(&buffer);
  yyjson_doc *json = yyjson_read(text, strlen(text), 0);
  free(text);
  /* An object in newer versions, else an array. */
  yyjson_val *elements = yyjson_obj_get(yyjson_doc_get_root(json), "elements");
  yyjson_arr_iter items = yyjson_arr_iter_with(elements);
  yyjson_obj_iter named = yyjson_obj_iter_with(elements);
  for (yyjson_val *element; (element = yyjson_is_obj(elements) ? yyjson_obj_iter_get_val(yyjson_obj_iter_next(&named))
                                                               : yyjson_arr_iter_next(&items));) {
    const char *url = yyjson_get_str(yyjson_obj_get(element, "originalUrl"));
    const char *attribute = yyjson_get_str(yyjson_obj_get(element, "attrPath"));
    if (!url || !attribute) continue;
    if (strncmp(url, "flake:", strlen("flake:")) == 0) url += strlen("flake:");
    /* "legacyPackages.x86_64-linux.kdePackages.kate" */
    const char *name = strncmp(attribute, "legacyPackages.", strlen("legacyPackages.")) == 0 ? attribute : NULL;
    for (int i = 0; name && i < 2; i++) name = (name = strchr(name, '.')) ? name + 1 : NULL;
    const char *dot = name ? strrchr(name, '.') : NULL;
    char *set = dot ? str_format("%.*s", (int)(dot - name), name) : str_copy(name ? "pkgs" : "");
    yyjson_arr_iter paths = yyjson_arr_iter_with(yyjson_obj_get(element, "storePaths"));
    for (yyjson_val *path_value; (path_value = yyjson_arr_iter_next(&paths));)
      if (yyjson_is_str(path_value)) source_add(&sources, yyjson_get_str(path_value), url, set);
  }
  yyjson_doc_free(json);
  list_sort(&sources);
  return sources;
}

static void set_source(Package *package, const char *source) {
  char *rest = str_copy(source ? source : "\t");
  package->input = str_next(&rest, '\t');
  package->set = rest ? rest : str_copy("");
}

/* first: where the packages of the current profile start. */
static void add_path(Installed *installed, size_t first, const Known *known, const StrList *manifest,
                     Origin origin, const char *path, const StoreName *name) {
  char *full_name = str_format("%s%s%s", name->pname, *name->version ? "-" : "", name->version);
  Mark mark = find_mark(known, origin, full_name, name->pname);
  Package *package = (Package *)installed_owner(installed, path);
  bool is_known = package != NULL;
  for (size_t i = first; !package && i < installed->count; i++)
    if (is_other_output(&installed->items[i], name)) package = &installed->items[i];

  if (!package) {
    installed->items = array_grow(installed->items, installed->count, sizeof *installed->items);
    package = &installed->items[installed->count++];
    *package = (Package){
      .pname = str_copy(name->pname),
      .version = str_copy(name->version),
      .origin = origin,
      .mark = mark,
    };
    const char *source = source_find(manifest, path);
    if (!source) source = source_find(&known->sources, path);
    bool configured = origin == FROM_SYSTEM || origin == FROM_HOME_MANAGER;
    if (!source && configured) source = source_find(&known->sources, full_name);
    /* The configuration may have changed since the last rebuild. */
    if (!source && configured) source = source_find(&known->sources, name->pname);
    set_source(package, source);
  }
  if (mark == MARK_MANUAL) package->mark = MARK_MANUAL;
  if (!is_known) list_add(&package->paths, path);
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

static void add_managed(Installed *installed, const char *path) {
  installed->managed = str_format("%s%s:", installed->managed, path);
}

static bool add_references(Installed *installed, size_t first, const Known *known, Origin origin, const char *profile) {
  StrList references = {0}, manifest = read_manifest(profile);
  bool succeeded = find_references(&installed->closure, &(StrList){(char *[]){(char *)profile}, 1}, &references);
  list_sort(&references);
  StoreName *names = store_names(&references, &installed->closure);
  for (size_t i = 0; succeeded && i < references.count; i++) {
    const char *path = references.items[i];
    if (strcmp(path, profile) == 0 || is_generated(path)) continue;
    if (is_home_manager(path)) {
      add_managed(installed, path);
      succeeded = add_references(installed, first, known, FROM_HOME_MANAGER, path);
    } else {
      add_path(installed, first, known, &manifest, origin, path, &names[i]);
    }
  }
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
  }
  return profiles;
}

static char *join(const StrList *list) {
  char *text = str_copy("");
  for (size_t i = 0; i < list->count; i++) text = str_format("%s%s%s", text, i ? ":" : "", list->items[i]);
  return text;
}

char *profiles_identity(void) {
  Origin from[PROFILE_COUNT];
  StrList profiles = active_profiles(from);
  return join(&profiles);
}

/* Writes "package, origin, mark, input, set, size, pname, version, hidden, store path..." rows. */
void installed_rows(const Installed *installed, Buffer *rows) {
  for (size_t i = 0; i < installed->count; i++) {
    const Package *package = &installed->items[i];
    char *row = str_format("package\t%d\t%d\t%s\t%s\t%lld\t%s\t%s\t%d", (int)package->origin, (int)package->mark,
                           package->input, package->set, package->size, package->pname, package->version, package->hidden);
    buffer_add(rows, row, strlen(row));
    for (size_t j = 0; j < package->paths.count; j++) {
      buffer_add(rows, "\t", 1);
      buffer_add(rows, package->paths.items[j], strlen(package->paths.items[j]));
    }
    buffer_add(rows, "\n", 1);
  }
}

static bool exists(const char *path) {
  return access(path, F_OK) == 0;
}

/* Whether the text is one digit, of most or less. */
static bool is_number(const char *text, int most) {
  return *text >= '0' && *text <= '0' + most && !text[1];
}

static void add_row(Installed *installed, const char *row) {
  char *rest = str_copy(row), *field[8];
  for (int i = 0; i < 8; i++) field[i] = str_next(&rest, '\t');
  /* The file may be damaged. */
  if (rest && is_number(field[0], FROM_DEFAULT) && is_number(field[1], MARK_MANUAL)) {
    Package package = {
      .input = field[2],
      .set = field[3],
      .size = atoll(field[4]),
      .pname = field[5],
      .version = field[6],
      .origin = (Origin)(*field[0] - '0'),
      .mark = (Mark)(*field[1] - '0'),
      .hidden = *field[7] == '1',
    };
    /* No profile keeps a hidden package from being garbage-collected. */
    for (const char *path; (path = str_next(&rest, '\t'));)
      if (!package.hidden || exists(path)) list_add(&package.paths, path);
    installed->items = array_grow(installed->items, installed->count, sizeof *installed->items);
    if (package.paths.count) installed->items[installed->count++] = package;
  }
}

/* The name and version without what tells a wrapper from what it wraps: "firefox-162.0" for
 * "firefox-unwrapped-162.0", "gcc-14.4" for "gcc-wrapper-14.4". */
static char *plain_name(const char *pname, const char *version) {
  static const char *const markers[] = {"-unwrapped", "-wrapped", "-wrapper"};
  char *name = str_format("%s%s%s", pname, *version ? "-" : "", version);
  for (size_t i = 0; i < sizeof markers / sizeof *markers; i++) {
    size_t length = strlen(markers[i]);
    for (char *found = name; (found = strstr(found, markers[i]));) {
      if (found[length] == '-' || !found[length]) memmove(found, found + length, strlen(found + length) + 1);
      else found += length;
    }
  }
  return name;
}

/* Those of the references that package, called plain, wraps if it refers to them. */
static StrList find_wrapped(const Installed *installed, const Package *package, const char *plain,
                            const StrList *references, const StoreName *names, char *const *plain_names) {
  StrList wrapped = {0};
  for (size_t i = 0; i < references->count; i++)
    if (strcmp(plain_names[i], plain) == 0 && !is_other_output(package, &names[i]) &&
        !installed_owner(installed, references->items[i]))
      list_add(&wrapped, references->items[i]);
  return wrapped;
}

/* Sets wrapped, one list for each package, to the store paths that it is only a wrapper of. */
static bool read_wrapped(const Installed *installed, StrList *wrapped) {
  StrList paths = {0}, references = {0};
  for (size_t i = 0; i < installed->count; i++)
    for (size_t j = 0; j < installed->items[i].paths.count; j++) list_add(&paths, installed->items[i].paths.items[j]);
  bool succeeded = find_references(&installed->closure, &paths, &references);
  StoreName *names = arena_alloc(references.count + 1, sizeof *names);
  char **plain_names = arena_alloc(references.count + 1, sizeof *plain_names);
  for (size_t i = 0; i < references.count; i++) {
    names[i] = store_name_parse(references.items[i]);
    plain_names[i] = plain_name(names[i].pname, names[i].version);
  }
  /* These are the references of all packages together, and one may need another build of what a
   * second one wraps. So look again for each package that seems to be a wrapper, asking all at once. */
  Running *queries = arena_alloc(installed->count + 1, sizeof *queries);
  for (size_t i = 0; i < installed->count; i++) {
    const Package *package = &installed->items[i];
    wrapped[i] = find_wrapped(installed, package, plain_name(package->pname, package->version), &references, names,
                              plain_names);
    bool ask = wrapped[i].count && !closure_has_all(&installed->closure, &package->paths);
    queries[i] = ask ? store_query_start("--references", &package->paths) : (Running){0};
  }
  for (size_t i = 0; i < installed->count; i++) {
    StrList own = {0}, confirmed = {0};
    if (queries[i].child) succeeded = store_query_finish(&queries[i], &own) && succeeded;
    else if (wrapped[i].count) closure_references(&installed->closure, &installed->items[i].paths, &own);
    for (size_t j = 0; j < wrapped[i].count; j++)
      if (list_has(&own, wrapped[i].items[j])) list_add(&confirmed, wrapped[i].items[j]);
    wrapped[i] = confirmed;
  }
  return succeeded;
}

static bool read_sizes(Installed *installed) {
  StrList paths = {0};
  StrList *wrapped = arena_alloc(installed->count + 1, sizeof *wrapped);
  bool succeeded = read_wrapped(installed, wrapped);
  for (size_t i = 0; i < installed->count; i++) {
    for (size_t j = 0; j < installed->items[i].paths.count; j++) list_add(&paths, installed->items[i].paths.items[j]);
    for (size_t j = 0; j < wrapped[i].count; j++) list_add(&paths, wrapped[i].items[j]);
  }
  long long *sizes = arena_alloc(paths.count + 1, sizeof *sizes);
  succeeded = succeeded && find_sizes(&installed->closure, &paths, sizes);
  for (size_t i = 0, next = 0; i < installed->count; i++) {
    size_t count = installed->items[i].paths.count + wrapped[i].count;
    for (size_t j = 0; succeeded && j < count; j++) installed->items[i].size += sizes[next++];
  }
  return succeeded;
}

static bool in_a_profile(const Installed *installed, const char *file) {
  for (size_t i = 0; i < installed->profiles.count; i++)
    if (exists(str_format("%s/%s", installed->profiles.items[i], file))) return true;
  return false;
}

/* Counts the commands or desktop entries in a folder of a store path, and those that a profile has too. */
static void count_files(const Installed *installed, const char *path, const char *folder, int *all, int *provided) {
  DIR *entries = opendir(str_format("%s/%s", path, folder));
  for (struct dirent *entry; entries && (entry = readdir(entries));) {
    if (*entry->d_name == '.') continue;
    ++*all;
    if (in_a_profile(installed, str_format("%s/%s", folder, entry->d_name))) ++*provided;
  }
  if (entries) closedir(entries);
}

/* Adds a package that no profile refers to, from a Known's unused, if that is because others
 * provide all its commands and desktop entries. Else it has none, or is not linked or not there yet. */
static void add_if_hidden(Installed *installed, const Known *known, const char *unused) {
  char *rest = str_copy(unused);
  Origin origin = strcmp(str_next(&rest, '\t'), "home") == 0 ? FROM_HOME_MANAGER : FROM_SYSTEM;
  StrList paths = {0};
  int all = 0, provided = 0;
  for (const char *path; (path = str_next(&rest, '\t'));) {
    if (!exists(path) || installed_owner(installed, path)) continue;
    list_add(&paths, path);
    count_files(installed, path, "bin", &all, &provided);
    count_files(installed, path, "share/applications", &all, &provided);
  }
  if (all > 0 && provided == all) {
    size_t first = installed->count;
    StoreName *names = store_names(&paths, &installed->closure);
    for (size_t i = 0; i < paths.count; i++)
      add_path(installed, first, known, &(StrList){0}, origin, paths.items[i], &names[i]);
    for (size_t i = first; i < installed->count; i++) installed->items[i].hidden = true;
  }
}

Running installed_closure_start(const Installed *installed) {
  return installed->failed || installed->closure.known ? (Running){0} : closure_start(&installed->profiles);
}

void installed_closure_finish(Installed *installed, const Running *running) {
  if (running->child) installed->closure = closure_finish(running);
}

/* before: from an earlier load, or NULL. */
static Installed load(const Known *known, const Installed *before) {
  Origin from[PROFILE_COUNT];
  Installed installed = {.profiles = active_profiles(from)};
  installed.identity = join(&installed.profiles);
  installed.managed = str_copy("");
  if (known->packages.count && known->identity && strcmp(known->identity, installed.identity) == 0) {
    for (size_t i = 0; i < known->packages.count; i++) add_row(&installed, known->packages.items[i]);
    return installed;
  }
  if (before) {
    installed.closure = before->closure;
  } else {
    Running running = installed_closure_start(&installed);
    installed_closure_finish(&installed, &running);
  }
  for (size_t i = 0; i < installed.profiles.count && !installed.failed; i++) {
    const char *profile = installed.profiles.items[i];
    if (from[i] == FROM_SYSTEM) add_managed(&installed, profile);
    installed.failed = !add_references(&installed, installed.count, known, from[i], profile);
  }
  for (size_t i = 0; i < known->unused.count && !installed.failed; i++)
    add_if_hidden(&installed, known, known->unused.items[i]);
  if (!installed.failed) installed.failed = !read_sizes(&installed);
  return installed;
}

Installed installed_load(const Known *known) {
  return load(known, NULL);
}

Installed installed_reload(const Installed *installed, const Known *known) {
  return load(known, installed);
}

const Package *installed_owner(const Installed *installed, const char *store_path) {
  for (size_t i = 0; i < installed->count; i++)
    if (list_has(&installed->items[i].paths, store_path)) return &installed->items[i];
  return NULL;
}

static bool is_called(const Package *package, const char *name) {
  return strcmp(package->pname, name) == 0 || (package->attribute && strcmp(package->attribute, name) == 0);
}

const Package *installed_find(const Installed *installed, const char *name, StrList *others) {
  const Package *best = NULL;
  int best_score = -1;
  /* Equal scores keep the first: packages are in order of profile, then path. */
  for (size_t i = 0; i < installed->count; i++) {
    const Package *package = &installed->items[i];
    if (!is_called(package, name)) continue;
    bool exact = package->attribute && strcmp(package->attribute, name) == 0;
    int score = 4 * !package->hidden + 2 * exact + (package->mark == MARK_MANUAL);
    if (score <= best_score) continue;
    best = package;
    best_score = score;
  }
  for (size_t i = 0; others && i < installed->count; i++)
    if (&installed->items[i] != best && is_called(&installed->items[i], name))
      list_add(others, installed->items[i].paths.items[0]);
  return best;
}
