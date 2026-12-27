#include "update.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <yyjson.h>

#include "cache.h"
#include "known.h"
#include "profiles.h"
#include "remote.h"
#include "run.h"
#include "str.h"
#include "ui.h"

/* ---- Progress ---- */

/* A part of a progress bar that shows how far a Nix program is. */
typedef struct {
  Progress *progress;
  double start, end; /* of this part of the bar */
  long done, total;
} Part;

/* Counts the steps that our expressions report (see common.nix), or the packages that
 * "nix search" reports. */
static void count_step(const char *line, void *context) {
  static const char steps[] = "trace: nixquery steps ", step[] = "trace: nixquery step";
  static const char package[] = "evaluating 'legacyPackages.";
  Part *part = context;
  if (strncmp(line, steps, strlen(steps)) == 0) part->total = atol(line + strlen(steps));
  else if (strcmp(line, step) == 0 || strncmp(line, package, strlen(package)) == 0) part->done++;
  else return;
  if (part->total <= 0) return;
  double done = part->done < part->total ? (double)part->done / (double)part->total : 1;
  progress_set(part->progress, part->start + (part->end - part->start) * done);
}

static void tick_spinner(void *context) {
  spinner_tick(context);
}

/* ---- Available packages ---- */

/* The version of the running NixOS, or NULL. */
static char *system_version(void) {
  const char *replacement = getenv("NIXQUERY_VERSION_FILE"); /* for tests */
  FILE *file = fopen(replacement ? replacement : "/run/current-system/nixos-version", "r");
  char *line = NULL;
  size_t capacity = 0;
  bool found = file && getline(&line, &capacity, file) > 0;
  if (file) fclose(file);
  if (found) {
    line[strcspn(line, "\n")] = '\0';
    return line;
  }
  free(line);
  return NULL;
}

/* Which list is wanted. */
typedef struct {
  char *version;        /* of NixOS, if its published list is the one to use, else NULL */
  const char *revision; /* part of version, else "" */
  char *key;            /* for the cache */
} Wanted;

static Wanted find_wanted(const Config *config) {
  Wanted wanted = {.version = config->nixpkgs_is_default ? system_version() : NULL};
  wanted.revision = wanted.version ? remote_revision(wanted.version) : NULL;
  if (!wanted.revision) {
    free(wanted.version);
    wanted.version = NULL;
    wanted.revision = "";
  }
  wanted.key = str_format("%s\t%s", config->nixpkgs, wanted.revision);
  return wanted;
}

static void wanted_free(Wanted *wanted) {
  free(wanted->version);
  free(wanted->key);
}

static bool has_key(const char *name, const char *key) {
  char *stored = cache_key(name);
  bool same = stored && strcmp(stored, key) == 0;
  free(stored);
  return same;
}

/* Sets that "nix search" leaves out. */
static const char *const EXTRA_SETS[] = {
  "emacsPackages", "rPackages", "python3Packages", "luaPackages", "coqPackages", "beamPackages",
};

/* About how many packages and sets "nix search" goes through. It does not say beforehand. */
enum { SEARCH_STEPS = 124000 };
/* How much of the time it takes; the rest is for the extra sets. */
#define SEARCH_SHARE 0.8

static void add_field(Buffer *rows, const char *text, const char *end) {
  for (const char *c = text ? text : ""; *c; c++) buffer_add(rows, strchr("\t\n\r", *c) ? " " : c, 1);
  buffer_add(rows, end, 1);
}

/* Reads all packages of a nixpkgs from Nix. NULL after printing why it failed. */
static char *read_packages(const char *nixpkgs) {
  ui_note("Rebuilding the search index: reading the packages of %s. This takes about half a minute.", nixpkgs);
  Progress progress = progress_start("search index");
  Part part = {.progress = &progress, .end = SEARCH_SHARE, .total = SEARCH_STEPS};
  RunResult result = run_watched((char *[]){"nix", "--extra-experimental-features", "nix-command flakes", "search",
                                            "-v", "--json", "--no-write-lock-file", (char *)nixpkgs, "^", NULL},
                                 &(Watcher){.line = count_step, .context = &part});
  char *reason = result.status == 0 ? NULL : run_nix_error(&result);
  yyjson_doc *json = reason ? NULL : yyjson_read(result.out, strlen(result.out), 0);
  yyjson_val *packages = yyjson_doc_get_root(json);
  if (!reason && !yyjson_is_obj(packages)) reason = str_copy("nix search gave no usable answer");
  run_result_free(&result);
  if (reason) {
    progress_end(&progress);
    ui_error("cannot read the packages of %s: %s", nixpkgs, reason);
    free(reason);
    yyjson_doc_free(json);
    return NULL;
  }
  Buffer rows = {0};
  size_t index, count;
  yyjson_val *name, *package;
  yyjson_obj_foreach(packages, index, count, name, package) {
    static const char *const names[] = {"pname", "version", "description"};
    /* "legacyPackages.x86_64-linux.ripgrep" */
    const char *attribute = strchr(yyjson_get_str(name), '.');
    attribute = attribute ? strchr(attribute + 1, '.') : NULL;
    if (!attribute) continue;
    add_field(&rows, attribute + 1, "\t");
    for (int i = 0; i < 3; i++)
      add_field(&rows, yyjson_get_str(yyjson_obj_get(package, names[i])), i < 2 ? "\t" : "\n");
  }
  yyjson_doc_free(json);

  size_t set_count = sizeof EXTRA_SETS / sizeof *EXTRA_SETS;
  for (size_t i = 0; i < set_count; i++) {
    progress_set(&progress, SEARCH_SHARE + (1 - SEARCH_SHARE) * (double)i / (double)set_count);
    NixArg args[] = {{"nixpkgs", nixpkgs}, {"set", EXTRA_SETS[i]}};
    char *problem = NULL, *set = run_nix_file("set.nix", args, 2, &problem);
    if (set) {
      buffer_add(&rows, set, strlen(set));
    } else {
      progress_end(&progress);
      ui_warn("skipped %s: %s", EXTRA_SETS[i], problem);
    }
    free(set);
    free(problem);
  }
  progress_end(&progress);
  return buffer_text(&rows);
}

/* Downloads the published list. NULL after printing why it failed; *published tells
 * whether there is one. */
static char *download_packages(const Wanted *wanted, bool *published) {
  ui_note("Rebuilding the search index: downloading the package list of nixpkgs %s.", wanted->revision);
  char *rows = NULL, *problem = NULL;
  Progress progress = progress_start("search index");
  RemoteStatus status = remote_packages(wanted->version, &rows, &problem, &progress);
  progress_end(&progress);
  *published = status != REMOTE_NOT_PUBLISHED;
  if (status == REMOTE_FAILED) ui_warn("cannot download the package list: %s", problem);
  free(problem);
  return rows;
}

static void update_nixpkgs(const Config *config, bool forced) {
  Wanted wanted = find_wanted(config);
  if (forced || (wanted.version && !has_key(PACKAGES_FILE, wanted.key))) {
    bool published = false;
    char *rows = wanted.version ? download_packages(&wanted, &published) : NULL;
    if (!published && forced) rows = read_packages(config->nixpkgs);
    else if (!published) ui_warn("nixpkgs %s has no published package list; to read it from Nix, run: "
                                 "n$ search --update", wanted.revision);
    if (rows) cache_write(PACKAGES_FILE, wanted.key, rows);
    free(rows);
  }
  wanted_free(&wanted);
}

void remind_update(const Config *config) {
  Wanted wanted = find_wanted(config);
  long days = cache_age(PACKAGES_FILE);
  if (!has_key(PACKAGES_FILE, wanted.key)) {
    ui_warn("the package list is not from the current nixpkgs; to update it, run: n$ search --update");
  } else if (!wanted.version && days >= 0) {
    char *age = days == 0 ? str_copy("today") : str_format("%ld day%s ago", days, days == 1 ? "" : "s");
    ui_note("Package list last updated %s. To update it, run: n$ search --update", age);
    free(age);
  }
  wanted_free(&wanted);
}

/* ---- Flake inputs ---- */

/* The key for a configuration's inputs: they change only with its flake.lock. */
static char *inputs_key(const char *flake) {
  char *path = str_format("%s/flake.lock", flake);
  FILE *file = fopen(path, "r");
  free(path);
  uint64_t hash = 14695981039346656037u; /* FNV-1a */
  for (int c; file && (c = getc(file)) != EOF;) hash = (hash ^ (uint64_t)c) * 1099511628211u;
  if (file) fclose(file);
  return str_format("%s\t%016llx", flake, (unsigned long long)hash);
}

void update_packages(const Config *config, bool forced) {
  char *key = inputs_key(config->flake);
  bool read_inputs = *config->flake && (forced || !has_key(INPUTS_FILE, key));
  Running inputs = {0};
  if (read_inputs) {
    ui_note("Rebuilding the search index: reading the packages of %s's flake inputs.", config->flake);
    NixArg args[] = {{"flake", config->flake}};
    inputs = run_nix_file_start("inputs.nix", args, 1);
  }
  update_nixpkgs(config, forced); /* meanwhile */
  if (read_inputs) {
    Progress progress = progress_start("flake inputs");
    Part part = {.progress = &progress, .end = 1};
    char *problem = NULL, *rows = run_nix_file_finish(&inputs, &(Watcher){.line = count_step, .context = &part}, &problem);
    progress_end(&progress);
    if (rows) {
      cache_write(INPUTS_FILE, key, rows);
    } else {
      ui_warn("cannot read %s's flake inputs: %s\nTo try again, run: n$ search --update", config->flake, problem);
      /* Keep the old packages, and do not try again at every search. */
      char *old_key = cache_key(INPUTS_FILE), *rest = old_key;
      bool same = old_key && strcmp(str_next(&rest, '\t'), config->flake) == 0;
      rows = same ? cache_rows(INPUTS_FILE) : NULL;
      cache_write(INPUTS_FILE, key, rows ? rows : "");
      free(old_key);
    }
    free(rows);
    free(problem);
  }
  free(key);
}

/* ---- Installed packages ---- */

/* The name of this computer, as used in a system configuration. */
static char *host_name(void) {
  char name[256] = "";
  gethostname(name, sizeof name - 1);
  char *local = strstr(name, ".local");
  if (local && local[strlen(".local")] == '\0') *local = '\0';
  return str_copy(name);
}

/* The names of the packages in the profiles, one per line, for manual.nix. */
static char *names_in_profiles(const Installed *installed) {
  Buffer names = {0};
  for (size_t i = 0; i < installed->count; i++) {
    const Package *package = &installed->items[i];
    if (package->hidden) continue;
    char *name = str_format("%s%s%s\n", package->pname, *package->version ? "-" : "", package->version);
    buffer_add(&names, name, strlen(name));
    free(name);
  }
  return buffer_text(&names);
}

/* The rows of manual.nix. NULL after printing why it failed. */
static char *read_manual(const char *flake, const Installed *installed) {
  if (!*flake) return str_copy("");
  char *host = host_name(), *user = user_name(), *names = names_in_profiles(installed), *problem = NULL;
  NixArg args[] = {{"flake", flake}, {"host", host}, {"user", user}, {"installed", names}};
  /* Nearly all of the time goes into evaluating the configuration, and Nix does not say how far it is. */
  Spinner spinner = spinner_start("Reading the configuration…");
  Running running = run_nix_file_start("manual.nix", args, 4);
  char *rows = run_nix_file_finish(&running, &(Watcher){.tick = tick_spinner, .context = &spinner}, &problem);
  spinner_end(&spinner);
  if (!rows) ui_warn("cannot read %s: %s", flake, problem);
  free(problem);
  free(names);
  free(host);
  free(user);
  return rows;
}

static void add_row(Buffer *rows, const char *kind, const char *value) {
  char *row = str_format("%s\t%s\n", kind, value);
  buffer_add(rows, row, strlen(row));
  free(row);
}

/* Writes everything that is known about these packages. */
static void write_installed(const char *key, const Known *known, const Installed *installed) {
  Buffer rows = {0};
  add_row(&rows, "managed", installed->managed);
  if (known->system) add_row(&rows, "known", "system");
  if (known->home) add_row(&rows, "known", "home");
  for (size_t i = 0; i < known->manual.count; i++) add_row(&rows, "manual", known->manual.items[i]);
  for (size_t i = 0; i < known->unused.count; i++) add_row(&rows, "unused", known->unused.items[i]);
  installed_rows(installed, &rows);
  cache_write(INSTALLED_FILE, key, rows.text);
  free(rows.text);
}

void update_installed(const Config *config) {
  char *identity = profiles_identity(), *key = str_format("%s\t%s", config->flake, identity);
  if (!has_key(INSTALLED_FILE, key)) {
    ui_note("Rebuilding the installed index.");
    Known known = known_load(config);
    Installed installed = installed_load(&known);
    /* The marks and sources stay the same if only the user's own profile has changed. */
    bool current = known.managed && strcmp(known.managed, installed.managed) == 0;
    char *manual = current || installed.failed ? NULL : read_manual(config->flake, &installed);
    if (manual) {
      known_free(&known);
      known = known_read(manual);
      installed_free(&installed);
      installed = installed_load(&known);
      current = true;
    }
    if (current && !installed.failed) write_installed(key, &known, &installed);
    free(manual);
    installed_free(&installed);
    known_free(&known);
  }
  free(key);
  free(identity);
}
