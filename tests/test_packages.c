#include "packages.h"

#include <stdlib.h>

#include "test.h"

static Entry entries[] = {
  {"btop", "btop", "1.4", ""},           {"btop-cuda", "btop", "1.4", ""},
  {"nettools", "net-tools", "2.10", ""}, {"net", "net-tools", "9", ""},
  {"zed2", "zed", "1", ""},              {"zed1", "zed", "1", ""},
  {"other", "x", "1", ""},               {"curl", "curl-full", "1", ""},
};

static void check(char *pname, char *version, const char *expected) {
  char *path[] = {"/nix/store/x"};
  Package package = {.pname = pname, .version = version, .paths = {path, 1}};
  Installed installed = {.items = &package, .count = 1};
  PackageList list = {.items = entries, .count = 8, .nixpkgs_count = 8};
  packages_match(&list, &installed);
  if (expected) CHECK_STR(package.attribute, expected);
  else CHECK(package.attribute == NULL);
  free(package.attribute);
  package.attribute = NULL;

  /* A flake input's package with exactly this path comes before any other. */
  char *attribute[] = {"input#name"};
  list.input_paths = (StrList){path, 1};
  list.input_attributes = (StrList){attribute, 1};
  packages_match(&list, &installed);
  CHECK_STR(package.attribute, "input#name");
  free(package.attribute);
}

int main(void) {
  check("btop", "1.4", "btop");
  check("btop", "1.3", "btop");         /* the pname itself, whatever the version */
  check("net-tools", "2.10", "nettools"); /* the same version before a shorter name */
  check("net-tools", "3", "net");
  check("zed", "1", "zed1"); /* the first alphabetically */
  check("curl", "1", "curl"); /* an attribute, though its pname differs */
  check("unknown", "1", NULL);
  return TEST_RESULT();
}
