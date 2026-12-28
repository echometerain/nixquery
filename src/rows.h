#ifndef ROWS_H
#define ROWS_H

#include <stdbool.h>
#include <stddef.h>

#include "str.h"
#include "ui.h"

/* Packages to print, as rows of name, version and mark. */

typedef struct {
  char *name, *version;
  const char *mark; /* "manual", "automatic", "" or one of these: */
  StrList outputs; /* those meant, "out" for the main one; empty for list */
  /* Only for list: */
  long long size;
  const char *set, *source; /* NULL if unknown; they belong to the installed packages */
  bool hidden;
} Row;

typedef struct {
  Row *items;
  size_t count;
} Rows;

#define DEPENDENCY "dependency" /* for list */
#define IN_PROFILE "profile"    /* for deps and deps-on */
Row *rows_add(Rows *rows, const char *name, const char *version, const char *mark);
void rows_merge(Rows *rows); /* puts them in order, with each name and version once */
void rows_print(Rows *rows, const Ui *ui); /* in order; when piped, the outputs have their own column */

const char *version_with_outputs(Row *row); /* such as "16.2.0 (lib)" */

int compare_names(const char *a, const char *b); /* ignores case, unless they are equal without it */
int compare_rows(const void *a, const void *b);  /* for qsort */

#endif
