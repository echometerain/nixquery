#ifndef KNOWN_H
#define KNOWN_H

#include <stdbool.h>

#include "config.h"
#include "str.h"

/* What the file of installed packages says about installed packages. All empty if it says nothing. */
typedef struct {
  StrList manual; /* sorted names, with and without version, of manually installed packages */
  StrList sources; /* sorted; see source_find */
  StrList unused;  /* "system|home<TAB>store path..." of configured packages that are not in the profiles */
  bool system, home; /* whether those parts of the configuration could be read */
  char *managed;   /* what they belong to: see Installed; NULL if unknown */
  StrList packages; /* the installed packages, as written by installed_rows... */
  char *identity;   /* ...when these profiles were active; NULL if there are none */
} Known;

/* The fields of a package in packages. After them come its store paths. */
enum { ROW_ORIGIN, ROW_MARK, ROW_INPUT, ROW_SET, ROW_SIZE, ROW_PNAME, ROW_VERSION, ROW_HIDDEN, ROW_FIELDS };
/* Splits one. Returns the store paths, still joined by tabs, or NULL if the row is too short. */
char *known_split_package(const char *row, char *field[ROW_FIELDS]);

Known known_read(char *rows); /* cuts up rows, which may be NULL */
Known known_load(const Config *config);
/* Where a package comes from, as "input<TAB>set", or NULL. The key is a store path or
 * a name with or without version, and each source is "key<TAB>input<TAB>set". */
const char *source_find(const StrList *sources, const char *key);
void source_add(StrList *sources, const char *key, const char *input, const char *set);

#endif
