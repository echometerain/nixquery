#include "config.h"

#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

bool folder_create(const char *folder) {
  char *path = str_copy(folder);
  for (char *slash = strchr(path + 1, '/'); slash; slash = strchr(slash + 1, '/')) {
    *slash = '\0';
    mkdir(path, 0777);
    *slash = '/';
  }
  mkdir(path, 0777);
  return is_folder(path);
}

static char *config_file(void) {
  return str_format("%s/nixquery/config", user_folder("XDG_CONFIG_HOME", ".config"));
}

static bool has_flake(const char *folder) {
  return access(str_format("%s/flake.nix", folder), F_OK) == 0;
}

static char *default_flake(void) {
  if (has_flake("/etc/nixos")) return str_copy("/etc/nixos");
  if (has_flake("/etc/nix-darwin")) return str_copy("/etc/nix-darwin");
  char *folder = str_format("%s/home-manager", user_folder("XDG_CONFIG_HOME", ".config"));
  return has_flake(folder) ? folder : str_copy("");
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

/* Writes to another file first, so that a failure keeps the old settings. */
bool config_save(const Config *config) {
  char *path = config_file();
  char *new_path = str_format("%s.new", path);
  char *slash = strrchr(path, '/');
  *slash = '\0';
  bool saved = folder_create(path);
  *slash = '/';

  FILE *file = saved ? fopen(new_path, "w") : NULL;
  if (file) {
    if (!config->flake_is_default) fprintf(file, "flake=%s\n", config->flake);
    if (!config->nixpkgs_is_default) fprintf(file, "nixpkgs=%s\n", config->nixpkgs);
  }
  return file && fclose(file) == 0 && rename(new_path, path) == 0;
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
