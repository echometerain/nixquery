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
  bool created = is_folder(path);
  free(path);
  return created;
}

static char *config_file(void) {
  char *folder = user_folder("XDG_CONFIG_HOME", ".config");
  char *file = str_format("%s/nixquery/config", folder);
  free(folder);
  return file;
}

static bool has_flake(const char *folder) {
  char *file = str_format("%s/flake.nix", folder);
  bool found = access(file, F_OK) == 0;
  free(file);
  return found;
}

static char *default_flake(void) {
  if (has_flake("/etc/nixos")) return str_copy("/etc/nixos");
  if (has_flake("/etc/nix-darwin")) return str_copy("/etc/nix-darwin");
  char *base = user_folder("XDG_CONFIG_HOME", ".config");
  char *folder = str_format("%s/home-manager", base);
  free(base);
  if (has_flake(folder)) return folder;
  free(folder);
  return str_copy("");
}

Config config_load(void) {
  Config config = {0};
  char *path = config_file();
  FILE *file = fopen(path, "r");
  free(path);
  char *line = NULL;
  size_t capacity = 0;
  while (file && getline(&line, &capacity, file) > 0) {
    line[strcspn(line, "\n")] = '\0';
    char *value = line;
    const char *name = str_next(&value, '=');
    char **setting = strcmp(name, "flake") == 0 ? &config.flake
                   : strcmp(name, "nixpkgs") == 0 ? &config.nixpkgs : NULL;
    if (!setting || !value || !*value) continue;
    free(*setting);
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

void config_free(Config *config) {
  free(config->flake);
  free(config->nixpkgs);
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
  saved = file && fclose(file) == 0 && rename(new_path, path) == 0;
  int reason = errno;
  free(new_path);
  free(path);
  errno = reason;
  return saved;
}

char *config_absolute(const char *flake) {
  if (flake[0] == '~' && (flake[1] == '/' || flake[1] == '\0'))
    return str_format("%s%s", home_folder(), flake + 1);
  /* "nixpkgs" is the registry entry, even next to a folder of that name. */
  if (flake[0] == '/' || strcmp(flake, DEFAULT_NIXPKGS) == 0 || !is_folder(flake)) return str_copy(flake);
  char *absolute = realpath(flake, NULL);
  return absolute ? absolute : str_copy(flake);
}
