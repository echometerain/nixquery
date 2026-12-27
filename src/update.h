#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>

#include "config.h"

/* Builds the index and puts it in the place of the old one. Returns an exit code.
 * only_if_needed: do nothing if the index is up to date. */
int update_index(const Config *config, bool only_if_needed);

#endif
