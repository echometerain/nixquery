#ifndef SEARCH_H
#define SEARCH_H

#include "packages.h"

/* Says that there is no such package, with up to three similar names. */
void print_unknown(const char *name, const PackageList *packages);

#endif
