#ifndef PROVIDERS_H
#define PROVIDERS_H

#include <stdbool.h>

#include "profiles.h"

/* Finds the packages that files in the profiles come from. */

/* The profiles in the order in which the shell looks for commands in them. */
StrList profiles_by_use(const Installed *installed);

/* The package whose copy of a file, such as "bin/ls", is used, or NULL. */
const Package *find_provider(const Installed *installed, const StrList *profiles, const char *file);

#endif
