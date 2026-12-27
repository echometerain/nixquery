#include "packages.h"

#include <stdlib.h>

#include "test.h"

static Entry entries[] = {
  {"btop", "btop", "1.4", ""},           {"btop-cuda", "btop", "1.4", ""},
  {"nettools", "net-tools", "2.10", ""}, {"net", "net-tools", "9", ""},
  {"zed2", "zed", "1", ""},              {"zed1", "zed", "1", ""},
  {"other", "x", "1", ""},               {"curl", "curl-full", "1", ""},
  {"python313Packages.requests", "requests", "2.34", ""}, {"python314Packages.requests", "requests", "2.34", ""},
  {"perl5Packages.URI", "URI", "5.36", ""}, {"perlPackages.URI", "URI", "5.36", ""},
  {"rubyPackages_4_0.rack", "rack", "3", ""}, {"rubyPackages_3_4.rack", "rack", "3", ""},
  {"requests", "requests", "2.34", ""},
  {"ark", "ark", "0.1", ""}, {"kdePackages.ark", "ark", "26.08", ""},
  {"tecla", "tecla", "1.6", ""}, {"gnome-tecla", "tecla", "51", ""}, {"haskellPackages.p11", "kit", "1", ""},
  {"killall", "psmisc", "23", ""}, {"psmisc", "psmisc", "23", ""}, {"rustc", "rustc", "1.9", ""},
  {"auto-cpufreq", "auto-cpufreq", "3.1", ""},
};
enum { COUNT = sizeof entries / sizeof *entries };

static void check_in_set(char *set, char *pname, char *version, const char *expected) {
  char *path[] = {"/nix/store/x"};
  Package package = {.set = set, .pname = pname, .version = version, .paths = {path, 1}};
  Installed installed = {.items = &package, .count = 1};
  PackageList list = {.items = entries, .count = COUNT, .nixpkgs_count = COUNT};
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

static void check(char *pname, char *version, const char *expected) {
  check_in_set("", pname, version, expected);
}

int main(void) {
  check("btop", "1.4", "btop");
  check("btop", "1.3", "btop");         /* the pname itself, whatever the version */
  check("net-tools", "2.10", "nettools"); /* the same version before a shorter name */
  check("net-tools", "3", "net");
  check("zed", "1", "zed1"); /* the first alphabetically */
  check("curl", "1", "curl"); /* an attribute, though its pname differs */
  check("tecla", "51", "gnome-tecla"); /* not another package that has the pname as attribute */
  check("tecla", "52", "tecla");
  check_in_set("kdePackages", "ark", "26.08", "kdePackages.ark");
  check_in_set("kdePackages", "ark", "26.04", "kdePackages.ark"); /* the set is known, whatever the version */
  check_in_set("kdePackages", "btop", "1.4", "btop"); /* the list does not have it there */
  check("unknown", "1", NULL);
  /* The store has the interpreter in the name; its version must fit the set. */
  check("python3.14-requests", "2.34", "python314Packages.requests");
  check("python3.13-requests", "2.34", "python313Packages.requests");
  check("python3.12-requests", "2.34", NULL);
  check("python3.14-requests", "2.33", NULL); /* another version, so perhaps not from this nixpkgs */
  check("perl5.42.3-URI", "5.36", "perlPackages.URI");
  check("ruby3.4-rack", "3", "rubyPackages_3_4.rack");
  check("p11-kit", "1", NULL);
  /* An application at the top level can have the interpreter in its name too. */
  check_in_set("pkgs", "python3.14-auto-cpufreq", "3.1", "auto-cpufreq");
  check_in_set("pkgs", "python3.14-auto-cpufreq", "3.0", NULL);
  check("python3.14-auto-cpufreq", "3.1", NULL); /* perhaps a library of that name */
  /* Store names made of an attribute and more */
  check("killall-psmisc", "23", "killall");
  check("killall-psmisc", "22", NULL);
  check("rustc-wrapper", "1.9", "rustc");
  return TEST_RESULT();
}
