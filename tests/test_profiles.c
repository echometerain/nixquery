#include "profiles.h"

#include <stdlib.h>
#include <unistd.h>

#include "config.h"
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

static void test_nothing_known(void) {
  use_profiles("system", "missing", "user", "user-again", "default");
  Installed all = installed_load(&(Known){0});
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
  CHECK(!find(&all, "home-manager-path", "") && !find(&all, "env-manifest.nix", "") &&
        !find(&all, "user-environment", ""));

  /* In the system profile and installed with nix profile: one package, manual. */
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
  all = installed_load(&(Known){0});
  check_find(&all, "firefox", HASH "13-firefox-162.0.1", 1);
  installed_free(&all);
}

static void test_known(void) {
  use_profiles("system", "missing", "user", "missing", "missing");
  Known known = {.system = true};
  list_add(&known.manual, "ripgrep-15.2.0");
  list_add(&known.manual, "curl");
  list_sort(&known.manual);

  Installed all = installed_load(&known);
  const Package *rg = find(&all, "ripgrep", "15.2.0"), *curl = find(&all, "curl", "8.17.0");
  const Package *procps = find(&all, "procps", "4.0.7"), *htop = find(&all, "htop", "3.4.1");
  CHECK(rg && rg->mark == MARK_MANUAL);
  CHECK(curl && curl->mark == MARK_MANUAL);
  CHECK(procps && procps->mark == MARK_AUTOMATIC);
  CHECK(htop && htop->mark == MARK_UNKNOWN);

  /* An exact attribute is preferred, although the other firefox is manual. */
  Package *system_firefox = (Package *)find(&all, "firefox", "162.0.1");
  system_firefox->attribute = str_copy("firefox");
  check_find(&all, "firefox", HASH "13-firefox-162.0.1", 1);
  free(system_firefox->attribute);
  system_firefox->attribute = str_copy("firefox-esr");
  check_find(&all, "firefox-esr", HASH "13-firefox-162.0.1", 0);
  check_find(&all, "firefox", HASH "20-firefox-163.0", 1);

  /* Written down and read back, without asking Nix. */
  Buffer rows = {0};
  installed_rows(&all, &rows);
  char *rest = rows.text;
  for (char *row; (row = str_next(&rest, '\n'));)
    if (*row) list_add(&known.packages, row + strlen("package\t"));
  known.identity = str_copy(all.identity);
  Installed again = installed_load(&known);
  Buffer rows_again = {0};
  installed_rows(&again, &rows_again);
  installed_free(&all);
  all = installed_load(&(Known){.system = true, .manual = known.manual});
  Buffer expected = {0};
  installed_rows(&all, &expected);
  CHECK_STR(rows_again.text, expected.text);

  /* Not used for other profiles. */
  use_profiles("missing", "missing", "missing", "missing", "default");
  Installed other = installed_load(&known);
  CHECK(other.count == 2 && find(&other, "foo", "1.0"));

  installed_free(&other);
  installed_free(&again);
  installed_free(&all);
  free(rows.text);
  free(rows_again.text);
  free(expected.text);
  known_free(&known);
}

/* Packages of the configuration that no profile refers to. */
static void test_hidden(void) {
  use_profiles("system", "missing", "user", "missing", "missing");
  Known known = {.system = true};
  char *rows[] = {
    str_format("system\t%s/store/" HASH "40-busybox-1.36-bin\t%s/store/" HASH "41-busybox-1.36-man", base, base),
    str_format("system\t%s/store/" HASH "42-unlinked-1.0", base), /* one of its commands is not in a profile */
    str_format("system\t%s/store/" HASH "43-no-commands-1.0", base),
    str_format("system\t%s/store/" HASH "44-firefox-150.0", base),
    str_format("system\t%s/store/" HASH "45-deleted-1.0", base),
    str_format("system\t%s/store/" HASH "12-ripgrep-15.2.0", base), /* is in a profile after all */
  };
  for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
    list_add(&known.unused, rows[i]);
    free(rows[i]);
  }
  list_add(&known.manual, "firefox-150.0");

  Installed all = installed_load(&known);
  const Package *busybox = find(&all, "busybox", "1.36"), *rg = find(&all, "ripgrep", "15.2.0");
  CHECK(busybox && busybox->hidden && busybox->paths.count == 2 && busybox->mark == MARK_AUTOMATIC);
  CHECK(rg && !rg->hidden);
  CHECK(!find(&all, "unlinked", "1.0") && !find(&all, "no-commands", "1.0") && !find(&all, "deleted", "1.0"));
  check_find(&all, "firefox", HASH "20-firefox-163.0", 2);

  /* Any other installed package is preferred, even one that was not manually installed. */
  use_profiles("system", "missing", "missing", "missing", "missing");
  Installed system_only = installed_load(&known);
  check_find(&system_only, "firefox", HASH "13-firefox-162.0.1", 1);
  installed_free(&system_only);

  /* Read back, unless it has been garbage-collected since. */
  Buffer written = {0};
  installed_rows(&all, &written);
  char *rest = written.text;
  for (char *row; (row = str_next(&rest, '\n'));)
    if (*row) list_add(&known.packages, row + strlen("package\t"));
  known.identity = str_copy(all.identity);
  use_profiles("system", "missing", "user", "missing", "missing");
  Installed again = installed_load(&known);
  busybox = find(&again, "busybox", "1.36");
  CHECK(again.count == all.count && busybox && busybox->hidden);
  installed_free(&again);
  char *path = store(HASH "44-firefox-150.0"), *moved = str_format("%s.moved", path);
  CHECK(rename(path, moved) == 0);
  again = installed_load(&known);
  CHECK(again.count == all.count - 1 && !find(&again, "firefox", "150.0"));
  CHECK(rename(moved, path) == 0);

  free(moved);
  free(path);
  free(written.text);
  installed_free(&again);
  installed_free(&all);
  known_free(&known);
}

/* What nix profile notes down. */
static void test_manifest(void) {
  char *path = store(HASH "05-user-environment/manifest.json");
  FILE *file = fopen(path, "w");
  CHECK(file != NULL);
  fprintf(file, "{\"version\":3,\"elements\":{"
                "\"a\":{\"attrPath\":\"legacyPackages.x86_64-linux.kdePackages.foo\",\"originalUrl\":\"flake:nixpkgs\","
                "\"storePaths\":[\"%s/store/" HASH "23-foo-1.0\"]},"
                "\"b\":{\"attrPath\":\"packages.x86_64-linux.default\",\"originalUrl\":\"github:x/y\","
                "\"storePaths\":[\"%s/store/" HASH "24-foo-1.0\"]},"
                "\"c\":{\"storePaths\":[\"/nowhere\"]}}}", base, base);
  fclose(file);
  use_profiles("missing", "missing", "default", "missing", "missing");
  Installed all = installed_load(&(Known){0});
  CHECK(all.count == 2);
  CHECK_STR(all.items[0].input, "nixpkgs");
  CHECK_STR(all.items[0].set, "kdePackages");
  CHECK_STR(all.items[1].input, "github:x/y");
  CHECK_STR(all.items[1].set, "");
  installed_free(&all);
  unlink(path);
  free(path);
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

  test_nothing_known();
  test_known();
  test_hidden();
  test_manifest();

  command = str_format("rm -r '%s'", base);
  CHECK(system(command) == 0);
  free(command);
  free(base);
  return TEST_RESULT();
}
