#include "update.h"

#include <cjson/cJSON.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "db.h"
#include "index.h"
#include "match.h"
#include "profiles.h"
#include "run.h"
#include "str.h"
#include "ui.h"

/* Sets that "nix search" leaves out. */
static const char *const EXTRA_SETS[] = {
  "emacsPackages", "rPackages", "python3Packages", "luaPackages", "coqPackages", "beamPackages",
};
enum { EXTRA_SET_COUNT = sizeof EXTRA_SETS / sizeof *EXTRA_SETS };

typedef struct {
  const Config *config;
  Db *db; /* the new index */
  Installed installed;
  Entry *entries; /* packages in nixpkgs; their text is in json and set_rows */
  size_t entry_count, entry_capacity;
  cJSON *json;
  char *set_rows[EXTRA_SET_COUNT];
  StrList input_paths, input_attributes; /* store paths of flake inputs' packages */
} Update;

/* Progress: "label    value", with the value following when it is known. */
static void show_step(const char *label) {
  fprintf(stderr, "%-20s ", label);
}

/* A number with thousands separators. */
static char *format_count(size_t count) {
  if (count < 1000) return str_format("%zu", count);
  char *thousands = format_count(count / 1000);
  char *text = str_format("%s,%03zu", thousands, count % 1000);
  free(thousands);
  return text;
}

static void put(Db *db, const char *kind, const char *name, const char *value) {
  char *key = str_format("%s:%s", kind, name);
  db_put(db, key, value);
  free(key);
}

static void put_package(Db *db, const Entry *entry) {
  char *value = str_format("%s\t%s\t%s", entry->pname, entry->version, entry->description);
  put(db, "pkg", entry->attr, value);
  free(value);
}

static void add_entry(Update *update, Entry entry) {
  if (update->entry_count == update->entry_capacity) {
    update->entry_capacity = 2 * update->entry_capacity + 1024;
    update->entries = mem_resize(update->entries, update->entry_capacity, sizeof *update->entries);
  }
  update->entries[update->entry_count++] = entry;
  put_package(update->db, &entry);
}

/* Reads "attribute, pname, version, description" fields. */
static Entry read_entry(char *fields) {
  const char *field[4];
  for (int i = 0; i < 4; i++) {
    const char *next = str_next(&fields, '\t');
    field[i] = next ? next : "";
  }
  return (Entry){field[0], field[1], field[2], field[3]};
}

/* A text member of a JSON object, on one line; "" if absent. */
static const char *json_text(const cJSON *object, const char *name) {
  char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
  if (!text) return "";
  for (char *c = text; *c; c++)
    if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
  return text;
}

static bool search_nixpkgs(Update *update) {
  RunResult result = run((char *[]){"nix", "--extra-experimental-features", "nix-command flakes", "search",
                                    "--json", "--no-write-lock-file", update->config->nixpkgs, "^", NULL});
  char *reason = result.status == 0 ? NULL : run_nix_error(&result);
  if (!reason) update->json = cJSON_Parse(result.out);
  if (!reason && !cJSON_IsObject(update->json)) reason = str_copy("nix search gave no usable answer");
  run_result_free(&result);
  if (reason) {
    fputc('\n', stderr);
    ui_error("cannot read %s: %s", update->config->nixpkgs, reason);
    free(reason);
    return false;
  }
  const cJSON *item;
  cJSON_ArrayForEach(item, update->json) {
    /* "legacyPackages.x86_64-linux.ripgrep" */
    const char *attr = strchr(item->string, '.');
    attr = attr ? strchr(attr + 1, '.') : NULL;
    if (!attr) continue;
    add_entry(update, (Entry){attr + 1, json_text(item, "pname"), json_text(item, "version"),
                              json_text(item, "description")});
  }
  return true;
}

/* Step 1: everything in nixpkgs. */
static bool add_packages(Update *update) {
  show_step("Packages");
  if (!search_nixpkgs(update)) return false;
  size_t searched = update->entry_count;

  char *problems[EXTRA_SET_COUNT] = {0};
  for (int i = 0; i < EXTRA_SET_COUNT; i++) {
    NixArg args[] = {{"nixpkgs", update->config->nixpkgs}, {"set", EXTRA_SETS[i]}};
    char *rest = update->set_rows[i] = run_nix_file("set.nix", args, 2, &problems[i]);
    for (char *row; rest && (row = str_next(&rest, '\n'));)
      if (*row) add_entry(update, read_entry(row));
  }

  char *count = format_count(searched), *extra = format_count(update->entry_count - searched);
  fprintf(stderr, "%s + %s in extra sets\n", count, extra);
  free(count);
  free(extra);
  for (int i = 0; i < EXTRA_SET_COUNT; i++) {
    if (problems[i]) ui_warn("skipped %s: %s", EXTRA_SETS[i], problems[i]);
    free(problems[i]);
  }
  return true;
}

/* The name of this computer, as used in a system configuration. */
static char *host_name(void) {
  char name[256] = "";
  gethostname(name, sizeof name - 1);
  char *local = strstr(name, ".local");
  if (local && local[strlen(".local")] == '\0') *local = '\0';
  return str_copy(name);
}

/* Takes the rows of system.nix. Returns the number of packages. */
static size_t add_configuration_rows(Update *update, char *rows) {
  size_t packages = 0;
  for (char *row; (row = str_next(&rows, '\n'));) {
    const char *kind = str_next(&row, '\t');
    if (!row) continue;
    if (strcmp(kind, "pkg") == 0) {
      Entry entry = read_entry(row);
      put_package(update->db, &entry);
      packages++;
      continue;
    }
    const char *first = str_next(&row, '\t'), *second = str_next(&row, '\t');
    if (strcmp(kind, "path") == 0 && second) {
      list_add(&update->input_paths, first);
      list_add(&update->input_attributes, second);
    } else if (strcmp(kind, "manual") == 0) {
      put(update->db, "manual", first, "");
      if (second && *second) put(update->db, "manual", second, "");
    } else if (strcmp(kind, "known") == 0) {
      put(update->db, "known", first, "");
    }
  }
  return packages;
}

static void keep_entry(const char *key, const char *value, void *context) {
  Update *update = context;
  bool from_input = strchr(value, '#') != NULL;
  if (strncmp(key, "pkg:", 4) == 0 && !strchr(key, '#')) return;
  if (strncmp(key, "path:", 5) != 0) {
    db_put(update->db, key, value);
  } else if (from_input) {
    list_add(&update->input_paths, key + 5);
    list_add(&update->input_attributes, value);
  }
}

/* Copies what the previous index says about the same configuration. */
static bool keep_configuration(Update *update) {
  Db *old = index_open(false);
  char *flake = old ? db_get(old, "meta:flake") : NULL;
  bool same = flake && strcmp(flake, update->config->flake) == 0;
  static const char *const kinds[] = {"pkg:", "path:", "manual:", "known:"};
  for (size_t i = 0; same && i < sizeof kinds / sizeof *kinds; i++) db_each(old, kinds[i], keep_entry, update);
  free(flake);
  db_close(old);
  return same;
}

/* Step 2: flake inputs and manual packages. Failing is not fatal. */
static void add_configuration(Update *update) {
  if (!*update->config->flake) return;
  show_step("Flake inputs");
  char *host = host_name(), *user = user_name(), *problem = NULL;
  NixArg args[] = {{"flake", update->config->flake}, {"host", host}, {"user", user}};
  char *rows = run_nix_file("system.nix", args, 3, &problem);
  if (rows) {
    char *count = format_count(add_configuration_rows(update, rows));
    fprintf(stderr, "%s\n", count);
    free(count);
  } else {
    fputs("not read\n", stderr);
    bool kept = keep_configuration(update);
    ui_warn("cannot read %s%s: %s", update->config->flake, kept ? ", so its previous data is kept" : "", problem);
  }
  free(rows);
  free(problem);
  free(host);
  free(user);
}

static int compare_entries(const void *a, const void *b) {
  const Entry *x = a, *y = b;
  int order = strcmp(x->pname, y->pname);
  return order ? order : strcmp(x->version, y->version);
}

/* The attributes with the name and version of an installed package, one per line. */
static char *find_candidates(Update *update) {
  qsort(update->entries, update->entry_count, sizeof *update->entries, compare_entries);
  const Entry *end = update->entries + update->entry_count;
  StrList names = {0};
  size_t length = 1;
  for (size_t i = 0; i < update->installed.count; i++) {
    Entry wanted = {.pname = update->installed.items[i].pname, .version = update->installed.items[i].version};
    const Entry *entry = bsearch(&wanted, update->entries, update->entry_count, sizeof wanted, compare_entries);
    while (entry && entry > update->entries && compare_entries(entry - 1, &wanted) == 0) entry--;
    for (; entry && entry < end && compare_entries(entry, &wanted) == 0; entry++) {
      list_add(&names, entry->attr);
      length += strlen(entry->attr) + 1;
    }
  }
  char *text = mem_resize(NULL, length, 1), *out = text;
  for (size_t i = 0; i < names.count; i++) out += sprintf(out, "%s\n", names.items[i]);
  *out = '\0';
  list_free(&names);
  return text;
}

/* Whether attribute a is a better name for a package than b, which may be NULL. */
static bool is_better_name(const char *a, const char *b) {
  if (!b) return true;
  size_t a_length = strlen(a), b_length = strlen(b);
  return a_length != b_length ? a_length < b_length : strcmp(a, b) < 0;
}

/* The best of the attributes listed for a store path, or NULL. */
static const char *best_attribute(const char *path, const StrList *paths, const StrList *attributes) {
  const char *best = NULL;
  for (size_t i = 0; i < paths->count; i++)
    if (strcmp(paths->items[i], path) == 0 && is_better_name(attributes->items[i], best))
      best = attributes->items[i];
  return best;
}

/* Whether nixpkgs has this attribute. */
static bool is_attribute(const Update *update, const char *name) {
  for (size_t i = 0; i < update->entry_count; i++)
    if (strcmp(update->entries[i].attr, name) == 0) return true;
  return false;
}

/* Step 3: which attribute each installed package is. */
static bool add_installed(Update *update) {
  show_step("Installed");
  char *candidates = find_candidates(update), *problem = NULL;
  NixArg args[] = {{"nixpkgs", update->config->nixpkgs}, {"attrs", candidates}};
  char *rows = run_nix_file("paths.nix", args, 2, &problem);
  free(candidates);
  if (!rows) {
    fputc('\n', stderr);
    ui_error("cannot find the installed packages in %s: %s", update->config->nixpkgs, problem);
    free(problem);
    return false;
  }
  StrList paths = {0}, attributes = {0};
  char *rest = rows;
  for (char *row; (row = str_next(&rest, '\n'));) {
    const char *path = str_next(&row, '\t');
    if (!row || !installed_owner(&update->installed, path)) continue;
    list_add(&paths, path);
    list_add(&attributes, row);
  }
  free(rows);

  for (size_t i = 0; i < update->installed.count; i++) {
    const Package *package = &update->installed.items[i];
    const char *by_pname = is_attribute(update, package->pname) ? package->pname : NULL;
    for (size_t j = 0; j < package->paths.count; j++) {
      const char *path = package->paths.items[j];
      const char *attribute = best_attribute(path, &paths, &attributes);
      if (!attribute) attribute = best_attribute(path, &update->input_paths, &update->input_attributes);
      if (!attribute) attribute = by_pname;
      if (attribute) put(update->db, "path", path, attribute);
    }
  }
  list_free(&paths);
  list_free(&attributes);
  return true;
}

static void add_meta(Update *update) {
  char *now = str_format("%lld", (long long)time(NULL));
  db_put(update->db, "meta:format", INDEX_FORMAT);
  db_put(update->db, "meta:flake", update->config->flake);
  db_put(update->db, "meta:nixpkgs", update->config->nixpkgs);
  db_put(update->db, "meta:profiles", update->installed.identity);
  db_put(update->db, "meta:updated", now);
  free(now);
}

/* Reads the packages back, now with their marks, and counts them. */
static bool show_installed(const Update *update) {
  Installed installed = installed_load(update->db);
  size_t manual = 0;
  bool system_unknown = false, home_unknown = false;
  for (size_t i = 0; i < installed.count; i++) {
    const Package *package = &installed.items[i];
    manual += package->mark == MARK_MANUAL;
    if (package->mark != MARK_UNKNOWN) continue;
    if (package->origin == FROM_HOME_MANAGER) home_unknown = true;
    else system_unknown = true;
  }
  char *count = format_count(installed.count), *by_hand = format_count(manual);
  fprintf(stderr, "%s, %s chosen by hand\n", count, by_hand);
  if (system_unknown) ui_warn("which system packages were chosen by hand is not known");
  if (home_unknown) ui_warn("which of Home Manager's packages were chosen by hand is not known");
  free(count);
  free(by_hand);
  bool succeeded = !installed.failed;
  installed_free(&installed);
  return succeeded;
}

static bool build(Update *update) {
  update->installed = installed_load(NULL);
  if (update->installed.failed || !add_packages(update)) return false;
  add_configuration(update);
  if (!add_installed(update)) return false;
  add_meta(update);
  if (!db_commit(update->db)) {
    fputc('\n', stderr);
    ui_error("cannot write the index; is the disk full?");
    return false;
  }
  return show_installed(update);
}

static void update_free(Update *update) {
  installed_free(&update->installed);
  free(update->entries);
  cJSON_Delete(update->json);
  for (int i = 0; i < EXTRA_SET_COUNT; i++) free(update->set_rows[i]);
  list_free(&update->input_paths);
  list_free(&update->input_attributes);
}

static bool is_up_to_date(const Config *config) {
  Db *db = index_open(false);
  char *identity = profiles_identity();
  bool current = db && index_is_current(db, config, identity);
  free(identity);
  db_close(db);
  return current;
}

/* Creates the empty database for the new index, with its parent folder. */
static bool create_index(Db **db, const char *folder) {
  char *parent = str_copy(folder);
  *strrchr(parent, '/') = '\0';
  DbStatus status = folder_create(parent) ? db_create(db, folder) : DB_BROKEN;
  if (status == DB_BUSY) ui_error("another update is running");
  else if (status != DB_OK) ui_error("cannot write to %s", parent);
  free(parent);
  return status == DB_OK;
}

int update_index(const Config *config, bool only_if_needed) {
  if (only_if_needed && is_up_to_date(config)) return 0;
  time_t start = time(NULL);
  char *folder = index_folder(), *new_folder = str_format("%s.new", folder);
  Update update = {.config = config};
  bool succeeded = create_index(&update.db, new_folder);
  if (succeeded) {
    succeeded = build(&update);
    db_close(update.db);
  }
  if (succeeded && db_replace(new_folder, folder) != DB_OK) {
    ui_error("cannot replace the old index; it may be in use, so try again");
    succeeded = false;
  }
  if (succeeded) fprintf(stderr, "Index updated in %lld s\n", (long long)(time(NULL) - start));
  update_free(&update);
  free(folder);
  free(new_folder);
  return succeeded ? 0 : 2;
}
