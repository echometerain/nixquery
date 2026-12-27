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

/* The name in a store path, without the hash. */
static const char *base_name(const char *path) {
  const char *slash = strrchr(path, '/');
  const char *base = slash ? slash + 1 : path;
  return strlen(base) > HASH_LENGTH && base[HASH_LENGTH] == '-' ? base + HASH_LENGTH + 1 : base;
}

StoreName store_name_parse(const char *path) {
  char *pname = str_copy(base_name(path));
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

bool store_name_ambiguous(const char *path) {
  StoreName name = store_name_parse(path);
  bool ambiguous = !*name.output && strchr(*name.version ? name.version : name.pname, '-');
  store_name_free(&name);
  return ambiguous;
}

bool store_name_from_deriver(const char *path, const char *deriver, StoreName *name) {
  static const char suffix[] = ".drv";
  const char *base = base_name(path);
  char *made = str_copy(base_name(deriver)); /* "bind-9.20" */
  size_t length = strlen(made);
  bool found = length > strlen(suffix) && strcmp(made + length - strlen(suffix), suffix) == 0;
  if (found) made[length -= strlen(suffix)] = '\0';
  found = found && strncmp(base, made, length) == 0 && base[length] == '-' && base[length + 1];
  if (found) {
    store_name_free(name);
    char *version = find_version(made);
    if (version) *version++ = '\0';
    *name = (StoreName){
      .pname = str_copy(made), .version = str_copy(version ? version : ""), .output = str_copy(base + length + 1)};
  }
  free(made);
  return found;
}

const char *store_output(const char *path, const char *pname, const char *version) {
  const char *rest = base_name(path) + strlen(pname);
  if (*version) rest += 1 + strlen(version);
  return *rest == '-' ? rest + 1 : "";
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
