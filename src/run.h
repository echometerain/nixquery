#ifndef RUN_H
#define RUN_H

#include <stddef.h>

/* Runs programs directly, never through a shell. */

typedef struct {
  int status; /* exit status; 127: program not found */
  char *out, *error;
} RunResult;

RunResult run(char *const argv[]); /* argv ends with NULL */
void run_result_free(RunResult *result);

/* Why a Nix program failed: the text after its last "error:", or that Nix is missing. */
char *run_nix_error(const RunResult *result);

typedef struct {
  const char *name, *value;
} NixArg;

/* Evaluates NIXQUERY_NIX_DIR/<file> without writing to the store. Returns its text,
 * or NULL with *error set to Nix's own message. */
char *run_nix_file(const char *file, const NixArg *args, size_t count, char **error);

#endif
