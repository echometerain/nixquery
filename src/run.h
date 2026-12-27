#ifndef RUN_H
#define RUN_H

#include <stddef.h>
#include <sys/types.h>

/* Runs programs directly, never through a shell. */

typedef struct {
  int status; /* exit status; 127: program not found */
  char *out, *error;
} RunResult;

/* Is given each line that a program writes to stderr, as soon as it does. */
typedef struct {
  void (*line)(const char *line, void *context);
  void *context;
} Watcher;

RunResult run(char *const argv[]); /* argv ends with NULL */
RunResult run_watched(char *const argv[], const Watcher *watcher);
void run_result_free(RunResult *result);

/* Why a Nix program failed: the text after its last "error:", or that Nix is missing. */
char *run_nix_error(const RunResult *result);

typedef struct {
  const char *name, *value;
} NixArg;

/* Evaluates NIXQUERY_NIX_DIR/<file> without writing to the store. Returns its text,
 * or NULL with *error set to Nix's own message. */
char *run_nix_file(const char *file, const NixArg *args, size_t count, char **error);

/* The same in two steps, to do something else meanwhile. */
typedef struct {
  pid_t child;
  int out, error; /* pipes to read from */
} Running;
Running run_nix_file_start(const char *file, const NixArg *args, size_t count);
char *run_nix_file_finish(const Running *running, const Watcher *watcher, char **error); /* watcher may be NULL */

#endif
