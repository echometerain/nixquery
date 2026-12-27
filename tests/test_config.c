#include "config.h"

#include <stdlib.h>
#include <unistd.h>

#include "str.h"
#include "test.h"

static void check_absolute(const char *flake, const char *expected) {
  char *actual = config_absolute(flake);
  CHECK_STR(actual, expected);
  free(actual);
}

int main(void) {
  char made[] = "/tmp/nixquery-config-XXXXXX";
  CHECK(mkdtemp(made) != NULL);
  char *base = realpath(made, NULL);
  setenv("HOME", base, 1);
  unsetenv("XDG_CONFIG_HOME");

  char *folder = user_folder("XDG_CONFIG_HOME", ".config");
  char *expected = str_format("%s/.config", base);
  CHECK_STR(folder, expected);
  free(folder);
  setenv("XDG_CONFIG_HOME", "/elsewhere", 1);
  folder = user_folder("XDG_CONFIG_HOME", ".config");
  CHECK_STR(folder, "/elsewhere");
  free(folder);
  unsetenv("XDG_CONFIG_HOME");

  /* No file: the defaults. */
  char *home_flake = str_format("%s/home-manager", expected);
  char *flake_file = str_format("%s/flake.nix", home_flake);
  bool nixos = access("/etc/nixos/flake.nix", F_OK) == 0;
  bool darwin = access("/etc/nix-darwin/flake.nix", F_OK) == 0;
  const char *first = nixos ? "/etc/nixos" : darwin ? "/etc/nix-darwin" : NULL;
  Config config = config_load();
  CHECK_STR(config.nixpkgs, "nixpkgs");
  CHECK_STR(config.flake, first ? first : "");
  CHECK(config.flake_is_default && config.nixpkgs_is_default);
  config_free(&config);

  CHECK(folder_create(home_flake) && folder_create(home_flake));
  fclose(fopen(flake_file, "w"));
  config = config_load();
  CHECK_STR(config.flake, first ? first : home_flake);
  config_free(&config);

  Config saved = {.flake = "/x?dir=a=b", .nixpkgs = "nixpkgs", .nixpkgs_is_default = true};
  CHECK(config_save(&saved));
  config = config_load();
  CHECK_STR(config.flake, "/x?dir=a=b");
  CHECK_STR(config.nixpkgs, "nixpkgs");
  CHECK(!config.flake_is_default && config.nixpkgs_is_default);
  config_free(&config);

  CHECK(chdir(home_flake) == 0);
  check_absolute(".", home_flake);
  check_absolute("..", expected);
  check_absolute("/etc/x", "/etc/x");
  check_absolute("github:a/b", "github:a/b");
  check_absolute("~", base);
  char *under_home = str_format("%s/dotfiles", base);
  check_absolute("~/dotfiles", under_home);
  CHECK(chdir(expected) == 0);
  check_absolute("home-manager", home_flake);
  CHECK(folder_create("nixpkgs"));
  check_absolute("nixpkgs", "nixpkgs");

  CHECK(chdir("/") == 0);
  char *command = str_format("rm -r '%s'", base);
  CHECK(system(command) == 0);
  free(command);
  free(under_home);
  free(flake_file);
  free(home_flake);
  free(expected);
  free(base);
  return TEST_RESULT();
}
