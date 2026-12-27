#ifndef INDEX_H
#define INDEX_H

#include <stdbool.h>

#include "config.h"
#include "db.h"

/* The index's layout version. Its keys are described in the design document:
 *   meta:format, meta:flake, meta:nixpkgs, meta:profiles
 *   meta:updated          time of the update, in seconds since the epoch
 *   pkg:<attribute>       pname, version, description
 *   path:<store path>     attribute
 *   manual:<store path>, manual:<pname>, known:system, known:home   (empty) */
#define INDEX_FORMAT "1"

char *index_folder(void);

/* NULL if there is no usable index. Says why, unless there is none and it is not required. */
Db *index_open(bool required);

/* Whether the index was built with these settings and profiles. */
bool index_is_current(Db *db, const Config *config, const char *profiles);

#endif
