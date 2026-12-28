#ifndef REMOTE_H
#define REMOTE_H

#include "ui.h"

/* The package list that NixOS publishes with each release. */

typedef enum { REMOTE_OK, REMOTE_NOT_PUBLISHED, REMOTE_FAILED } RemoteStatus;

/* The nixpkgs revision in a NixOS version such as "26.11.20261220.1fbe61b", or NULL. */
const char *remote_revision(const char *version);

/* Downloads the list for exactly this NixOS version. On success *rows holds
 * "attribute, pname, version, description" lines, to be freed; on failure *problem says why. */
RemoteStatus remote_packages(const char *version, char **rows, char **problem, Progress *progress);

#endif
