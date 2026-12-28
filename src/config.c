#include "config.h"

#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "files.h"
#include "str.h"

#define DEFAULT_NIXPKGS "nixpkgs"

static const char *home_folder(void) {
  const char *home = getenv("HOME");
  if (home && *home) return home;
  const struct passwd *user = getpwuid(getuid());
  return user ? user->pw_dir : "/";
}

char *user_name(void) {
  const char *name = getenv("USER");
  if (name && *name) return str_copy(name);
  const struct passwd *user = getpwuid(getuid());
  return str_copy(user ? user->pw_name : "");
}

char *user_folder(const char *variable, const char *fallback) {
  const char *folder = getenv(variable);
  if (folder && *folder == '/') return str_copy(folder);
  return str_format("%s/%s", home_folder(), fallback);
}

static bool is_folder(const char *path) {
  struct stat info;
  return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

static char *config_file(void) {
  return str_format("%s/nixquery/config", user_folder("XDG_CONFIG_HOME", ".config"));
}

static char *default_flake(void) {
  if (has_file("/etc/nixos", "flake.nix")) return str_copy("/etc/nixos");
  if (has_file("/etc/nix-darwin", "flake.nix")) return str_copy("/etc/nix-darwin");
  char *folder = str_format("%s/home-manager", user_folder("XDG_CONFIG_HOME", ".config"));
  return has_file(folder, "flake.nix") ? folder : str_copy("");
}

Config config_load(void) {
  Config config = {0};
  FILE *file = fopen(config_file(), "r");
  char *line = NULL;
  size_t capacity = 0;
  while (file && getline(&line, &capacity, file) > 0) {
    line[strcspn(line, "\n")] = '\0';
    char *value = line;
    const char *name = str_next(&value, '=');
    char **setting = strcmp(name, "flake") == 0 ? &config.flake
                   : strcmp(name, "nixpkgs") == 0 ? &config.nixpkgs : NULL;
    if (!setting || !value || !*value) continue;
    *setting = str_copy(value);
  }
  free(line);
  if (file) fclose(file);

  config.flake_is_default = !config.flake;
  config.nixpkgs_is_default = !config.nixpkgs;
  if (!config.flake) config.flake = default_flake();
  if (!config.nixpkgs) config.nixpkgs = str_copy(DEFAULT_NIXPKGS);
  return config;
}

bool config_save(const Config *config) {
  const char *flake = config->flake_is_default ? "" : str_format("flake=%s\n", config->flake);
  const char *nixpkgs = config->nixpkgs_is_default ? "" : str_format("nixpkgs=%s\n", config->nixpkgs);
  return file_replace(config_file(), "%s%s", flake, nixpkgs);
}

char *config_absolute(const char *flake) {
  if (flake[0] == '~' && (flake[1] == '/' || flake[1] == '\0'))
    return str_format("%s%s", home_folder(), flake + 1);
  /* "nixpkgs" is the registry entry, even next to a folder of that name. */
  if (flake[0] == '/' || strcmp(flake, DEFAULT_NIXPKGS) == 0 || !is_folder(flake)) return str_copy(flake);
  char *resolved = realpath(flake, NULL);
  char *absolute = str_copy(resolved ? resolved : flake);
  free(resolved);
  return absolute;
}
