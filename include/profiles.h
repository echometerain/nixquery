#ifndef PROFILES_H
#define PROFILES_H

#include <stdbool.h>
#include <stddef.h>

#include "closure.h"
#include "known.h"
#include "run.h"
#include "store_path.h"
#include "str.h"

typedef enum { MARK_UNKNOWN, MARK_AUTOMATIC, MARK_MANUAL } Mark;
typedef enum { FROM_SYSTEM, FROM_HOME_MANAGER, FROM_USER, FROM_DEFAULT } Origin;

typedef struct {
  char *pname, *version;
  char *attribute; /* in the package list; NULL unless packages_match has found it */
  StrList paths; /* one per installed output */
  Origin origin;
  char *input; /* the flake input it comes from, such as "nixpkgs"; "" if unknown */
  char *set;   /* its package set there, such as "kdePackages"; "pkgs": top level; "" if unknown */
  Mark mark;
  long long size; /* of its own outputs, and of what it is only a wrapper of, in bytes */
  bool hidden;    /* in the configuration, but other packages provide all its commands and desktop entries */
} Package;

typedef struct {
  Package *items; /* in the order of the profiles */
  size_t count;
  StrList profiles; /* resolved */
  char *identity;   /* the resolved profiles, joined by ':' */
  char *managed;    /* the parts that a configuration makes: system profiles and home-manager-path */
  bool failed;      /* Nix could not be asked; the reason has been printed */
  Closure closure;  /* of the profiles; only known if they had to be read, or after installed_closure_finish */
} Installed;

/* The active profiles, resolved, joined by ':'. Does not run Nix. */
char *profiles_identity(void);

/* Reads the profiles, or what is known about them if they have not changed since. */
Installed installed_load(const Known *known);
/* Reads the same profiles again, now that more is known, without asking Nix about them again. */
Installed installed_reload(const Installed *installed, const Known *known);
void installed_rows(const Installed *installed, Buffer *rows); /* for the cache */

/* The best match for an attribute or pname. others gets the store paths passed
 * over, and may be NULL. */
const Package *installed_find(const Installed *installed, const char *name, StrList *others);

/* Sets installed->closure, in two steps. If it is not known afterwards, ask nix-store. Finish it before
 * other programs: its answer is long, and Nix waits until it is read. */
Running installed_closure_start(const Installed *installed);
void installed_closure_finish(Installed *installed, const Running *running);

/* The package that has this store path, or NULL. */
const Package *installed_owner(const Installed *installed, const char *store_path);

/* Whether a store path is a profile, or something Nix generated for one, and not a package. */
bool is_part_of_profile(const Installed *installed, const char *path);

/* The parts of the names of store paths, with outputs of any name. Asks nix-store about those that
 * closure does not have. */
StoreName *store_names(const StrList *paths, const Closure *closure);

/* nix-store -q OPTION PATHS. Prints an error and returns false on failure. */
bool store_query(const char *option, const StrList *paths, StrList *result);
Running store_query_start(const char *option, const StrList *paths); /* the same in two steps */
bool store_query_finish(const Running *running, StrList *result);
/* The same from cache.nixos.org, for the store paths of the package called name. */
bool cache_query(const char *option, const StrList *paths, const char *name, StrList *result);

#endif
