#include "files.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool has_file(const char *folder, const char *file) {
  return access(str_format("%s/%s", folder, file), F_OK) == 0;
}

StrList folder_names(const char *folder) {
  StrList names = {0};
  DIR *entries = opendir(folder);
  for (struct dirent *entry; entries && (entry = readdir(entries));) list_add(&names, entry->d_name);
  if (entries) closedir(entries);
  return names;
}

bool folder_create(const char *folder) {
  char *path = str_copy(folder);
  for (char *slash = strchr(path + 1, '/'); slash; slash = strchr(slash + 1, '/')) {
    *slash = '\0';
    mkdir(path, 0777);
    *slash = '/';
  }
  mkdir(path, 0777);
  struct stat info;
  return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

char *file_rest(FILE *file) {
  Buffer buffer = {0};
  char chunk[65536];
  for (size_t count; (count = fread(chunk, 1, sizeof chunk, file)) > 0;) buffer_add(&buffer, chunk, count);
  fclose(file);
  return buffer_text(&buffer);
}

bool file_replace(const char *path, const char *format, ...) {
  char *new_path = str_format("%s.%ld", path, (long)getpid());
  char *folder = str_format("%.*s", (int)(strrchr(path, '/') - path), path);
  FILE *file = folder_create(folder) ? fopen(new_path, "w") : NULL;
  if (!file) return false;
  va_list args;
  va_start(args, format);
  bool written = vfprintf(file, format, args) >= 0;
  va_end(args);
  written = fclose(file) == 0 && written;
  if (written && rename(new_path, path) == 0) return true;
  int reason = errno;
  unlink(new_path);
  errno = reason;
  return false;
}
