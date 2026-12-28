#ifndef STORE_PATH_H
#define STORE_PATH_H

#include <stdbool.h>

/* The parts of a store path's name. Never NULL; "" if absent. */
typedef struct {
  char *pname, *version, *output;
} StoreName;

StoreName store_name_parse(const char *path);
char *store_full_name(const char *pname, const char *version); /* "jq-1.8.2"; version may be "" */

/* Whether the name may end with an output that store_name_parse does not know, such as "host" in
 * "bind-9.20-host". Only the derivation that made it tells. */
bool store_name_ambiguous(const char *path);
/* The parts, given the derivation's path. False if it does not help, and then *name stays as it is. */
bool store_name_from_deriver(const char *path, const char *deriver, StoreName *name);

/* The output that a path of the package with this pname and version is; "" for the main one. */
const char *store_output(const char *path, const char *pname, const char *version);

const char *store_dir(void); /* $NIX_STORE_DIR or /nix/store */

/* "/nix/store/x-y/bin/z" -> "/nix/store/x-y"; NULL if outside the store. */
char *store_path_root(const char *path);

#endif
