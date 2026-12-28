#ifndef PACKAGES_H
#define PACKAGES_H

#include <stddef.h>

#include "config.h"
#include "match.h"
#include "profiles.h"

/* All available packages: nixpkgs and the flake inputs of the configuration. */
typedef struct {
  Entry *items;
  size_t count;
  size_t nixpkgs_count;    /* the first ones; the rest are from flake inputs */
  char *text, *input_text; /* hold what the entries point to */
  StrList input_paths, input_attributes; /* store paths of flake inputs' packages, in pairs */
} PackageList;

PackageList packages_load(const Config *config); /* empty if there is no list yet; free it */
void packages_free(PackageList *list);

/* Finds the attributes of installed packages, where the list has them. */
void packages_match(const PackageList *list, Installed *installed);

#endif
