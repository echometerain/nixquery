#ifndef KNOWN_H
#define KNOWN_H

#include <stdbool.h>

#include "config.h"
#include "str.h"

/* What the file of installed packages says about installed packages. All empty if it says nothing. */
typedef struct {
  StrList manual; /* sorted store paths and pnames of packages chosen by hand */
  bool system, home; /* whether those parts of the configuration could be read */
  char *managed;   /* what they belong to: see Installed; NULL if unknown */
  StrList packages; /* the installed packages, as written by installed_rows... */
  char *identity;   /* ...when these profiles were active; NULL if there are none */
} Known;

Known known_read(char *rows); /* cuts up rows, which may be NULL */
Known known_load(const Config *config);
void known_free(Known *known);

#endif
