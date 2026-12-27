#ifndef STORE_PATH_H
#define STORE_PATH_H

/* The parts of a store path's name. Never NULL; "" if absent. */
typedef struct {
  char *pname, *version, *output;
} StoreName;

StoreName store_name_parse(const char *path);
void store_name_free(StoreName *name);

const char *store_dir(void); /* $NIX_STORE_DIR or /nix/store */

/* "/nix/store/x-y/bin/z" -> "/nix/store/x-y"; NULL if outside the store. */
char *store_path_root(const char *path);

#endif
