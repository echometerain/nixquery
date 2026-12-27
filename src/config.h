#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>

typedef struct {
  char *flake, *nixpkgs; /* flake is "" if there is none */
  bool flake_is_default, nixpkgs_is_default;
} Config;

Config config_load(void);
bool config_save(const Config *config); /* only values that are not defaults */
void config_free(Config *config);

/* ".", "~/x", "/x" and existing folders become absolute; others stay as they are. */
char *config_absolute(const char *flake);

/* A base folder, such as ("XDG_CACHE_HOME", ".cache"). */
/* $USER, or the name of the user running this. */
char *user_name(void);

char *user_folder(const char *variable, const char *fallback);
bool folder_create(const char *folder); /* with its parents */

#endif
