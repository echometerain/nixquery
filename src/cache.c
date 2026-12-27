#include "cache.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "str.h"
#include "ui.h"

#define FORMAT "nixquery 1\t" /* starts the first line; change it when the layout changes */

static char *cache_path(const char *name) {
  char *folder = user_folder("XDG_CACHE_HOME", ".cache");
  char *path = str_format("%s/nixquery/%s", folder, name);
  free(folder);
  return path;
}

/* Opens a file and reads its key. NULL if it cannot be used. */
static FILE *open_cache(const char *name, char **key) {
  char *path = cache_path(name);
  FILE *file = fopen(path, "r");
  free(path);
  char *line = NULL;
  size_t capacity = 0;
  if (file && getline(&line, &capacity, file) > 0 && strncmp(line, FORMAT, strlen(FORMAT)) == 0) {
    line[strcspn(line, "\n")] = '\0';
    *key = str_copy(line + strlen(FORMAT));
    free(line);
    return file;
  }
  free(line);
  if (file) fclose(file);
  return NULL;
}

char *cache_key(const char *name) {
  char *key = NULL;
  FILE *file = open_cache(name, &key);
  if (file) fclose(file);
  return key;
}

char *cache_rows(const char *name) {
  char *key = NULL;
  FILE *file = open_cache(name, &key);
  free(key);
  if (!file) return NULL;
  Buffer rows = {0};
  char chunk[65536];
  for (size_t count; (count = fread(chunk, 1, sizeof chunk, file)) > 0;) buffer_add(&rows, chunk, count);
  fclose(file);
  return buffer_text(&rows);
}

long cache_age(const char *name) {
  char *path = cache_path(name);
  struct stat info;
  bool found = stat(path, &info) == 0;
  free(path);
  if (!found) return -1;
  long age = (long)((time(NULL) - info.st_mtime) / (24 * 60 * 60));
  return age > 0 ? age : 0;
}

bool cache_write(const char *name, const char *key, const char *rows) {
  char *path = cache_path(name);
  char *new_path = str_format("%s.%ld", path, (long)getpid());
  char *slash = strrchr(path, '/');
  *slash = '\0';
  bool written = folder_create(path);
  *slash = '/';
  FILE *file = written ? fopen(new_path, "w") : NULL;
  if (file) fprintf(file, FORMAT "%s\n%s", key, rows);
  written = file && !ferror(file);
  if (file && fclose(file) != 0) written = false;
  written = written && rename(new_path, path) == 0;
  if (!written) {
    ui_error("cannot write %s: %s", path, strerror(errno));
    unlink(new_path);
  }
  free(new_path);
  free(path);
  return written;
}
