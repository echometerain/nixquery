#ifndef CACHE_H
#define CACHE_H

#include <stdbool.h>

/* Text files in ~/.cache/nixquery. The first line of each names the nixquery
 * version and commit that wrote it, then its key: what the rest was made from. */

#define PACKAGES_FILE "packages.tsv" /* key: nixpkgs setting, revision */
#define INPUTS_FILE "inputs.tsv"     /* key: configuration flake, hash of its flake.lock */
#define INSTALLED_FILE "installed.tsv" /* key: configuration flake, active profiles */

char *cache_key(const char *name);  /* NULL if there is no such file; one from another nixquery is deleted */
char *cache_rows(const char *name); /* what follows the key; NULL likewise; free it */
long cache_age(const char *name);   /* whole days since it was written; -1 if there is none */

/* Replaces a file in one step. Prints an error and returns false on failure. */
bool cache_write(const char *name, const char *key, const char *rows);

#endif
