#ifndef SHARED_H
#define SHARED_H

#include <getopt.h>

#include "commands.h"
#include "profiles.h"

/* What several commands need. */

enum { FOUND = 0, NOTHING = 1, ERROR = 2 }; /* exit codes */

/* The next option's value, -1 after the last one, or '?' after printing an error. */
int next_option(int argc, char **argv, const struct option *options);
/* The only argument of a command without options, or NULL after printing an error. */
const char *only_argument(int argc, char **argv, const char *what);

Installed load_installed(const App *app);
void find_attributes(const App *app, Installed *installed);
Installed load_matched(const App *app); /* with their attributes, for commands that accept those */

#endif
