#include "profiles.h"

#include <stdlib.h>
#include <unistd.h>

#include "index.h"
#include "test.h"

static char *base;

static char *store(const char *name) {
  return str_format("%s/store/%s", base, name);
}
#define HASH "000000000000000000000000000000"

/* Profiles by position: two system ones, two user ones, the default one. */
static void use_profiles(const char *a, const char *b, const char *c, const char *d, const char *e) {
  char *list = str_format("%s/profiles/%s:%s/profiles/%s:%s/profiles/%s:%s/profiles/%s:%s/profiles/%s",
                          base, a, base, b, base, c, base, d, base, e);
  setenv("NIXQUERY_PROFILES", list, 1);
  free(list);
}

static const Package *find(const Installed *installed, const char *pname, const char *version) {
  const Package *found = NULL;
  for (size_t i = 0; i < installed->count; i++) {
    const Package *p = &installed->items[i];
    if (strcmp(p->pname, pname) != 0 || strcmp(p->version, version) != 0) continue;
    if (!found) found = p;
  }
  return found;
}

static void check_find(const Installed *installed, const char *name, const char *store_name, size_t other_count) {
  StrList others = {0};
  const Package *found = installed_find(installed, name, &others);
  char *path = store(store_name);
  CHECK(found != NULL);
  if (found) CHECK_STR(found->paths.items[0], path);
  CHECK(others.count == other_count);
  CHECK(!list_has(&others, path));
  free(path);
  list_free(&others);
}

static void put_path(Db *db, const char *key, const char *store_name, const char *value) {
  char *path = store(store_name);
  char *full = str_format("%s:%s", key, path);
  db_put(db, full, value);
  free(full);
  free(path);
}

static void test_without_index(void) {
  use_profiles("system", "missing", "user", "user-again", "default");
  Installed all = installed_load(NULL);
  CHECK(!all.failed);
  CHECK(all.profiles.count == 3);
  char *identity = str_format("%s/store/" HASH "01-system-path:%s/store/" HASH "02-user-environment:%s/store/"
                              HASH "05-user-environment", base, base, base);
  CHECK_STR(all.identity, identity);
  free(identity);

  const Package *jq = find(&all, "jq", "1.8.2");
  CHECK(jq && jq->paths.count == 2 && jq->origin == FROM_SYSTEM && jq->mark == MARK_UNKNOWN);
  CHECK(find(&all, "jq", "1.7") != NULL);
  const Package *htop = find(&all, "htop", "3.4.1");
  CHECK(htop && htop->origin == FROM_HOME_MANAGER && htop->mark == MARK_UNKNOWN);
  if (htop) CHECK_STR(htop->name, "htop");
  CHECK(!find(&all, "home-manager-path", "") && !find(&all, "env-manifest.nix", "") &&
        !find(&all, "user-environment", ""));

  /* In the system profile and chosen with nix profile: one package, manual. */
  size_t cowsays = 0;
  for (size_t i = 0; i < all.count; i++) cowsays += strcmp(all.items[i].pname, "cowsay") == 0;
  const Package *cowsay = find(&all, "cowsay", "3.8.4");
  CHECK(cowsays == 1 && cowsay && cowsay->mark == MARK_MANUAL);

  const Package *foo = find(&all, "foo", "1.0");
  CHECK(foo && foo->origin == FROM_DEFAULT && foo->mark == MARK_AUTOMATIC);

  check_find(&all, "firefox", HASH "20-firefox-163.0", 1); /* the manual one */
  check_find(&all, "foo", HASH "23-foo-1.0", 1);           /* the first path */
  CHECK(installed_find(&all, "Firefox", NULL) == NULL);

  char *path = store(HASH "11-jq-1.8.2-man");
  CHECK(installed_owner(&all, path) == jq);
  free(path);
  CHECK(installed_owner(&all, "/nowhere") == NULL);
  installed_free(&all);

  /* Both firefox packages automatic or unknown: the first profile's. */
  use_profiles("system", "user", "missing", "missing", "missing");
  all = installed_load(NULL);
  check_find(&all, "firefox", HASH "13-firefox-162.0.1", 1);
  installed_free(&all);
}

static void test_with_index(void) {
  use_profiles("system", "missing", "user", "missing", "missing");
  char *folder = str_format("%s/index", base);
  Db *db;
  CHECK(db_create(&db, folder) == DB_OK);
  put_path(db, "path", HASH "13-firefox-162.0.1", "firefox-esr");
  put_path(db, "path", HASH "20-firefox-163.0", "firefox-beta");
  put_path(db, "path", HASH "10-jq-1.8.2-bin", "jq");
  put_path(db, "manual", HASH "12-ripgrep-15.2.0", "");
  db_put(db, "manual:curl", "");
  db_put(db, "known:system", "");
  CHECK(db_commit(db));

  Installed all = installed_load(db);
  const Package *rg = find(&all, "ripgrep", "15.2.0"), *curl = find(&all, "curl", "8.17.0");
  const Package *procps = find(&all, "procps", "4.0.7"), *htop = find(&all, "htop", "3.4.1");
  CHECK(rg && rg->mark == MARK_MANUAL);
  CHECK(curl && curl->mark == MARK_MANUAL);
  CHECK(procps && procps->mark == MARK_AUTOMATIC);
  CHECK(htop && htop->mark == MARK_UNKNOWN);
  /* The attribute is preferred, although the other firefox is manual. */
  check_find(&all, "firefox-esr", HASH "13-firefox-162.0.1", 0);
  check_find(&all, "firefox", HASH "20-firefox-163.0", 1);
  installed_free(&all);

  put_path(db, "path", HASH "13-firefox-162.0.1", "firefox");
  db_put(db, "known:home", "");
  CHECK(db_commit(db));
  all = installed_load(db);
  check_find(&all, "firefox", HASH "13-firefox-162.0.1", 1);
  htop = find(&all, "htop", "3.4.1");
  CHECK(htop && htop->mark == MARK_AUTOMATIC);
  installed_free(&all);
  db_close(db);
  free(folder);
}

static void test_index(void) {
  setenv("XDG_CACHE_HOME", base, 1);
  char *folder = index_folder();
  char *expected = str_format("%s/nixquery/index", base);
  CHECK_STR(folder, expected);
  CHECK(index_open(false) == NULL);

  Db *db;
  char *parent = str_format("%s/nixquery", base);
  CHECK(folder_create(parent));
  CHECK(db_create(&db, folder) == DB_OK);
  db_put(db, "meta:format", "0");
  CHECK(db_commit(db));
  db_close(db);
  CHECK(index_open(true) == NULL);

  CHECK(db_create(&db, folder) == DB_OK);
  db_put(db, "meta:format", INDEX_FORMAT);
  db_put(db, "meta:flake", "/f");
  db_put(db, "meta:nixpkgs", "nixpkgs");
  db_put(db, "meta:profiles", "a:b");
  CHECK(db_commit(db));
  db_close(db);
  db = index_open(true);
  CHECK(db != NULL);
  CHECK(index_is_current(db, &(Config){.flake = "/f", .nixpkgs = "nixpkgs"}, "a:b"));
  CHECK(!index_is_current(db, &(Config){.flake = "/g", .nixpkgs = "nixpkgs"}, "a:b"));
  CHECK(!index_is_current(db, &(Config){.flake = "/f", .nixpkgs = "other"}, "a:b"));
  CHECK(!index_is_current(db, &(Config){.flake = "/f", .nixpkgs = "nixpkgs"}, "a"));
  db_close(db);
  free(parent);
  free(expected);
  free(folder);
}

int main(void) {
  char made[] = "/tmp/nixquery-profiles-XXXXXX";
  CHECK(mkdtemp(made) != NULL);
  base = realpath(made, NULL);
  char *command = str_format("\"$TEST_DIR/fake-store.sh\" '%s'", base);
  CHECK(system(command) == 0);
  free(command);
  char *path = str_format("%s/stub:%s", getenv("TEST_DIR"), getenv("PATH"));
  setenv("PATH", path, 1);
  free(path);
  char *store_folder = str_format("%s/store", base);
  setenv("NIX_STORE_DIR", store_folder, 1);
  free(store_folder);

  test_without_index();
  test_with_index();
  test_index();

  command = str_format("rm -r '%s'", base);
  CHECK(system(command) == 0);
  free(command);
  free(base);
  return TEST_RESULT();
}
