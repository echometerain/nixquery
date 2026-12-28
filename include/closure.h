#ifndef CLOSURE_H
#define CLOSURE_H

#include <stdbool.h>
#include <stddef.h>

#include "run.h"
#include "str.h"

/* Everything that some store paths need, read with one "nix path-info". */

typedef struct {
  char *path;
  const char *deriver; /* "" if unknown */
  long long size;
  size_t *references; /* positions in the closure */
  size_t reference_count;
} StorePath;

typedef struct {
  StorePath *items; /* sorted by path */
  size_t count; /* 0 if it was not read */
} Closure;

Running closure_start(const StrList *paths);
/* For the same paths. Prints an error and returns false on failure. */
bool closure_finish(const Running *running, const StrList *paths, Closure *closure);
bool closure_load(const StrList *paths, Closure *closure); /* both steps */

const StorePath *closure_find(const Closure *closure, const char *path); /* or NULL */
bool closure_has_all(const Closure *closure, const StrList *paths);

/* These add what the paths refer to, or what in the closure refers to one of them. Each is added once, in order. */
void closure_references(const Closure *closure, const StrList *paths, StrList *result);
void closure_referrers(const Closure *closure, const StrList *paths, StrList *result);

/* The size of the paths and everything they need. */
long long closure_size(const Closure *closure, const StrList *paths);

#endif
