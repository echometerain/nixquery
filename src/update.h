#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>

#include "config.h"

/* Brings what `search` reads up to date: the list of available packages, and those of
 * the configuration's flake inputs.
 *
 * On NixOS the list published for the system's nixpkgs is downloaded whenever that
 * revision changes. With another nixpkgs, or outside NixOS, the list is read from Nix,
 * and only if forced. Problems are printed, and the old files stay. */
void update_packages(const Config *config, bool forced);

/* With a list that is not updated by itself, says how old it is. */
void remind_update(const Config *config);

/* Writes the list of installed packages, with which are manually installed, if the profiles
 * have changed since the last time. */
void update_installed(const Config *config);

#endif
