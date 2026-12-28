#ifndef CLOSURE_H
#define CLOSURE_H

#include <stdbool.h>
#include <stddef.h>

#include "run.h"
#include "str.h"

/* Everything that some store paths need, read with one "nix path-info" instead of a nix-store for each question. */

typedef struct {
  char *path;
  const char *deriver; /* "" if unknown */
  long long size;
  size_t *references; /* positions in the closure */
  size_t reference_count;
} StorePath;

typedef struct {
  StorePath *items; /* sorted by path */
  size_t count;
  bool known; /* false: Nix did not give a usable answer, so ask nix-store */
} Closure;

Running closure_start(const StrList *paths);
Closure closure_finish(const Running *running); /* prints nothing on failure */

const StorePath *closure_find(const Closure *closure, const char *path); /* or NULL */
bool closure_has_all(const Closure *closure, const StrList *paths);

/* These add what the paths refer to, or what in the closure refers to one of them. Each is added once, in order. */
void closure_references(const Closure *closure, const StrList *paths, StrList *result);
void closure_referrers(const Closure *closure, const StrList *paths, StrList *result);

/* The size of the paths and everything they need. */
long long closure_size(const Closure *closure, const StrList *paths);

#endif
