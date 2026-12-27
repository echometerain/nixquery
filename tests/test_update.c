#include "update.h"

#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "db.h"
#include "index.h"
#include "profiles.h"
#include "str.h"
#include "test.h"

#define HASH "000000000000000000000000000000"

static char *base, *index_path, *new_path, *log_path;
static Config config = {.flake = "/config", .nixpkgs = "nixpkgs"};

static void check_value(const char *key, const char *expected) {
  Db *db = index_open(true);
  char *value = db ? db_get(db, key) : NULL;
  db_close(db);
  if (expected) {
    if (!value || strcmp(value, expected) != 0) fprintf(stderr, "key %s:\n", key);
    CHECK_STR(value, expected);
  } else {
    if (value) fprintf(stderr, "key %s:\n", key);
    CHECK(value == NULL);
  }
  free(value);
}

static void check_path(const char *kind, const char *name, const char *expected) {
  char *key = str_format("%s:%s/store/%s", kind, base, name);
  check_value(key, expected);
  free(key);
}

/* Runs an update with some of the stubs failing. */
static int update(const char *failing, bool only_if_needed) {
  setenv("STUB_FAIL", failing, 1);
  int code = update_index(&config, only_if_needed);
  unsetenv("STUB_FAIL");
  return code;
}

static void test_contents(void) {
  check_value("pkg:ripgrep", "ripgrep\t15.2.0\tUtility that combines the usability of The Silver "
                             "Searcher with the raw speed of grep");
  check_value("pkg:emacsPackages.benchstat", "benchstat\t1.0\tCompare benchmarks");
  check_value("pkg:zen-browser#twilight", "zen-twilight\t1.28t\tPrivate web browser");

  check_path("path", HASH "15-procps-4.0.7", "procps"); /* the shortest, then the first */
  check_path("path", HASH "10-jq-1.8.2-bin", "jq");
  check_path("path", HASH "40-jq-1.8.2-dev", NULL);   /* not installed */
  check_path("path", HASH "16-cowsay-3.8.4", "cowsay"); /* another build: by pname */
  check_path("path", HASH "19-nixos-enter", NULL);
  check_path("path", HASH "18-gnome-calculator-49.1", "tools#calc"); /* exact, so before pname */
  check_path("path", HASH "42-zen-twilight-1.28t", NULL);

  check_path("manual", HASH "12-ripgrep-15.2.0", "");
  check_value("manual:curl", "");
  check_value("known:system", "");
  check_value("known:home", "");
  check_value("meta:format", INDEX_FORMAT);
  check_value("meta:flake", "/config");
  check_value("meta:nixpkgs", "nixpkgs");
  char *identity = profiles_identity();
  check_value("meta:profiles", identity);
  free(identity);

  Db *db = index_open(true);
  char *updated = db ? db_get(db, "meta:updated") : NULL;
  db_close(db);
  long age = updated ? (long)time(NULL) - atol(updated) : -1;
  CHECK(age >= 0 && age < 60);
  free(updated);
}

static void test_failures_in_steps(void) {
  /* The configuration: the previous entries are kept. */
  CHECK(update("system", false) == 0);
  check_value("pkg:zen-browser#twilight", "zen-twilight\t1.28t\tPrivate web browser");
  check_value("manual:curl", "");
  check_value("known:system", "");
  check_path("path", HASH "18-gnome-calculator-49.1", "tools#calc");

  /* ...unless they came from another configuration. */
  config.flake = "/other";
  CHECK(update("system", false) == 0);
  check_value("pkg:zen-browser#twilight", NULL);
  check_value("known:system", NULL);
  config.flake = "/config";
  CHECK(update("", false) == 0);

  /* One extra set: the rest is indexed. */
  CHECK(update("set-emacsPackages", false) == 0);
  check_value("pkg:emacsPackages.benchstat", NULL);
  check_value("pkg:python3Packages.requests", "requests\t2.32.5\tHTTP library for Python");

  /* Anything else: the old index stays. */
  CHECK(update("search", false) == 2);
  CHECK(update("paths", false) == 2);
  check_value("pkg:python3Packages.requests", "requests\t2.32.5\tHTTP library for Python");
  check_value("pkg:emacsPackages.benchstat", NULL);
  CHECK(update("", false) == 0);
  check_value("pkg:emacsPackages.benchstat", "benchstat\t1.0\tCompare benchmarks");
}

static void test_killed_and_parallel(void) {
  Db *db;
  CHECK(db_create(&db, new_path) == DB_OK);
  db_put(db, "pkg:leftover", "x");
  CHECK(db_commit(db));
  CHECK(update("", false) == 2); /* open elsewhere */
  db_close(db);
  CHECK(update("", false) == 0);
  check_value("pkg:leftover", NULL);
  check_value("pkg:firefox", "firefox\t162.0.1\tWeb browser built from Firefox source tree");
}

static bool nix_was_run(void) {
  struct stat info;
  bool ran = stat(log_path, &info) == 0;
  unlink(log_path);
  return ran;
}

static void test_if_needed(void) {
  nix_was_run();
  CHECK(update("", true) == 0);
  CHECK(!nix_was_run());

  char *profiles = str_copy(getenv("NIXQUERY_PROFILES"));
  char *fewer = str_format("%s/profiles/system", base);
  setenv("NIXQUERY_PROFILES", fewer, 1);
  CHECK(update("", true) == 0);
  CHECK(nix_was_run());
  CHECK(update("", true) == 0);
  CHECK(!nix_was_run());
  setenv("NIXQUERY_PROFILES", profiles, 1);
  free(fewer);
  free(profiles);

  config.nixpkgs = "other";
  CHECK(update("", true) == 0);
  CHECK(nix_was_run());
  config.nixpkgs = "nixpkgs";
}

static void test_without_configuration(void) {
  config.flake = "";
  nix_was_run();
  CHECK(update("system", false) == 0); /* system.nix is not even tried */
  check_value("meta:flake", "");
  check_value("known:system", NULL);
  config.flake = "/config";
}

int main(void) {
  char made[] = "/tmp/nixquery-update-XXXXXX";
  CHECK(mkdtemp(made) != NULL);
  base = realpath(made, NULL);
  char *setup = str_format("\"$TEST_DIR/fake-store.sh\" '%s'", base);
  CHECK(system(setup) == 0);
  char *path = str_format("%s/stub:%s", getenv("TEST_DIR"), getenv("PATH"));
  char *store = str_format("%s/store", base);
  char *profiles = str_format("%s/profiles/system::%s/profiles/user", base, base);
  log_path = str_format("%s/log", base);
  setenv("PATH", path, 1);
  setenv("NIX_STORE_DIR", store, 1);
  setenv("NIXQUERY_PROFILES", profiles, 1);
  setenv("XDG_CACHE_HOME", base, 1);
  setenv("STUB_LOG", log_path, 1);
  index_path = index_folder();
  new_path = str_format("%s.new", index_path);

  CHECK(update("search", false) == 2);
  CHECK(update("", true) == 0);
  test_contents();
  test_failures_in_steps();
  test_killed_and_parallel();
  test_if_needed();
  test_without_configuration();

  char *cleanup = str_format("rm -r '%s'", base);
  CHECK(system(cleanup) == 0);
  free(cleanup);
  free(setup);
  free(path);
  free(store);
  free(profiles);
  free(log_path);
  free(index_path);
  free(new_path);
  free(base);
  return TEST_RESULT();
}
