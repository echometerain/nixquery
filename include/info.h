#ifndef INFO_H
#define INFO_H

#include "commands.h"
#include "profiles.h"

/* The installed package with this attribute, if it has another name in the store: that of
 * python3Packages.requests is "python3.14-requests". */
const Package *find_by_full_name(const App *app, const Installed *installed, const char *name);

#endif
