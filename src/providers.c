#include "providers.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "store_path.h"

bool has_file(const char *folder, const char *file) {
  return access(str_format("%s/%s", folder, file), F_OK) == 0;
}

/* Replaces the first link in a store path by its target. False if there is none. */
static bool follow_one_link(char **path) {
  char *root = store_path_root(*path);
  if (!root) return false;
  size_t end = strlen(root);
  for (;;) {
    char target[PATH_MAX];
    char *start = str_format("%.*s", (int)end, *path);
    ssize_t length = readlink(start, target, sizeof target - 1);
    if (length > 0) {
      target[length] = '\0';
      *strrchr(start, '/') = '\0';
      *path = str_format("%s%s%s%s", *target == '/' ? "" : start, *target == '/' ? "" : "/", target, *path + end);
      return true;
    }
    if ((*path)[end] == '\0') return false;
    end += 1 + strcspn(*path + end + 1, "/");
  }
}

/* The installed package that a profile's file leads to, or NULL. */
static const Package *follow_to_package(const Installed *installed, const char *profile, const char *file) {
  enum { MOST_LINKS = 40 };
  if (!has_file(profile, file)) return NULL;
  char *path = str_format("%s/%s", profile, file);
  const Package *package = NULL;
  for (int i = 0; i < MOST_LINKS && !package; i++) {
    char *root = store_path_root(path);
    package = root ? installed_owner(installed, root) : NULL;
    if (!package && !follow_one_link(&path)) break;
  }
  return package;
}

StrList profiles_by_use(const Installed *installed) {
  StrList ordered = {0};
  const char *variable = getenv("PATH");
  char *folders = str_copy(variable ? variable : ""), *rest = folders;
  for (char *folder; (folder = str_next(&rest, ':'));) {
    size_t length = strlen(folder);
    if (length <= 4 || strcmp(folder + length - 4, "/bin") != 0) continue;
    folder[length - 4] = '\0'; /* bin itself may be a link that leaves the profile */
    char *profile = realpath(folder, NULL);
    if (profile && list_has(&installed->profiles, profile) && !list_has(&ordered, profile))
      list_add(&ordered, profile);
    free(profile);
  }
  for (size_t i = 0; i < installed->profiles.count; i++)
    if (!list_has(&ordered, installed->profiles.items[i])) list_add(&ordered, installed->profiles.items[i]);
  return ordered;
}

const Package *find_provider(const Installed *installed, const StrList *profiles, const char *file) {
  const Package *provider = NULL;
  for (size_t i = 0; i < profiles->count && !provider; i++)
    provider = follow_to_package(installed, profiles->items[i], file);
  return provider;
}
