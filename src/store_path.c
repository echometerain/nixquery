#include "store_path.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "str.h"

enum { HASH_LENGTH = 32 };

static const char *const outputs[] = {
  "bin", "dev", "lib", "man", "doc", "info", "out", "debug",
  "devdoc", "devman", "dist", "terminfo", "static",
};

/* The '-' before the version: the first one followed by a digit. */
static char *find_version(char *name) {
  for (char *dash = strchr(name, '-'); dash; dash = strchr(dash + 1, '-'))
    if (isdigit((unsigned char)dash[1])) return dash;
  return NULL;
}

static bool is_output(const char *name) {
  for (size_t i = 0; i < sizeof outputs / sizeof *outputs; i++)
    if (strcmp(name, outputs[i]) == 0) return true;
  return false;
}

StoreName store_name_parse(const char *path) {
  const char *slash = strrchr(path, '/');
  const char *base = slash ? slash + 1 : path;
  if (strlen(base) > HASH_LENGTH && base[HASH_LENGTH] == '-') base += HASH_LENGTH + 1;

  char *pname = str_copy(base);
  char *version = find_version(pname);
  char *output = NULL;
  if (version) {
    *version++ = '\0';
    output = strrchr(version, '-');
    if (output && is_output(output + 1)) *output++ = '\0';
    else output = NULL;
  }
  return (StoreName){
    .pname = pname,
    .version = str_copy(version ? version : ""),
    .output = str_copy(output ? output : ""),
  };
}

void store_name_free(StoreName *name) {
  free(name->pname);
  free(name->version);
  free(name->output);
}

const char *store_dir(void) {
  const char *folder = getenv("NIX_STORE_DIR");
  return folder && *folder ? folder : "/nix/store";
}

char *store_path_root(const char *path) {
  const char *store = store_dir();
  size_t length = strlen(store);
  if (strncmp(path, store, length) != 0 || path[length] != '/' || path[length + 1] == '\0') return NULL;
  char *root = str_copy(path);
  char *end = strchr(root + length + 1, '/');
  if (end) *end = '\0';
  return root;
}
