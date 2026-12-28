#include "run.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "str.h"

enum { NOT_FOUND = 127, READ_SIZE = 65536, TICK = 100 /* ms */ };

/* Reads what is available. False at the end of the stream. */
static bool read_some(Buffer *buffer, int file) {
  char chunk[READ_SIZE];
  ssize_t count = read(file, chunk, sizeof chunk);
  if (count > 0) buffer_add(buffer, chunk, (size_t)count);
  return count > 0 || (count < 0 && errno == EINTR);
}

static void run_child(char *const argv[], const int out[2], const int error[2], bool allow_unfree) {
  int input = open("/dev/null", O_RDONLY);
  if (input < 0) _exit(NOT_FOUND - 1);
  dup2(input, STDIN_FILENO);
  dup2(out[1], STDOUT_FILENO);
  dup2(error[1], STDERR_FILENO);
  close(out[0]);
  close(out[1]);
  close(error[0]);
  close(error[1]);
  if (allow_unfree) setenv("NIXPKGS_ALLOW_UNFREE", "1", 1);
  execvp(argv[0], argv);
  _exit(NOT_FOUND);
}

static Running start(char *const argv[], bool allow_unfree) {
  int out[2], error[2];
  if (pipe(out) != 0 || pipe(error) != 0) {
    perror("n$: pipe");
    exit(2);
  }
  pid_t child = fork();
  if (child < 0) {
    perror("n$: fork");
    exit(2);
  }
  if (child == 0) run_child(argv, out, error, allow_unfree);
  close(out[1]);
  close(error[1]);
  return (Running){.child = child, .out = out[0], .error = error[0]};
}

/* Passes on the complete lines after *seen. */
static void watch(const Watcher *watcher, Buffer *buffer, size_t *seen) {
  char *end;
  while (*seen < buffer->length && (end = memchr(buffer->text + *seen, '\n', buffer->length - *seen))) {
    *end = '\0';
    watcher->line(buffer->text + *seen, watcher->context);
    *end = '\n';
    *seen = (size_t)(end + 1 - buffer->text);
  }
}

RunResult run_finish(const Running *running, const Watcher *watcher) {
  /* Both at once: a program that fills one pipe would otherwise wait forever. */
  Buffer buffers[2] = {{0}, {0}};
  struct pollfd files[2] = {{.fd = running->out, .events = POLLIN}, {.fd = running->error, .events = POLLIN}};
  size_t seen = 0;
  bool ticks = watcher && watcher->tick;
  while (files[0].fd >= 0 || files[1].fd >= 0) {
    int ready = poll(files, 2, ticks ? TICK : -1);
    if (ticks) watcher->tick(watcher->context);
    if (ready <= 0) continue;
    for (int i = 0; i < 2; i++) {
      if (files[i].fd < 0 || !files[i].revents) continue;
      bool more = read_some(&buffers[i], files[i].fd);
      if (watcher && watcher->line && i == 1) watch(watcher, &buffers[i], &seen);
      if (more) continue;
      close(files[i].fd);
      files[i].fd = -1;
    }
  }

  int status = 0;
  while (waitpid(running->child, &status, 0) < 0 && errno == EINTR) continue;
  return (RunResult){
    .status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status),
    .out = buffer_text(&buffers[0]),
    .error = buffer_text(&buffers[1]),
  };
}

Running run_start(char *const argv[]) {
  return start(argv, false);
}

RunResult run(char *const argv[]) {
  return run_watched(argv, NULL);
}

RunResult run_watched(char *const argv[], const Watcher *watcher) {
  Running running = run_start(argv);
  return run_finish(&running, watcher);
}

void run_result_free(RunResult *result) {
  free(result->out);
  free(result->error);
}

char *run_nix_error(const RunResult *result) {
  if (result->status == NOT_FOUND) return str_copy("Nix was not found; is it installed and on your PATH?");
  str_clean(result->error, "\t\n");
  const char *text = result->error;
  for (const char *next = text; (next = strstr(next, "error:"));) text = next += strlen("error:");
  while (isspace((unsigned char)*text)) text++;
  size_t length = strlen(text);
  while (length && isspace((unsigned char)text[length - 1])) length--;
  if (length == 0) return str_format("Nix failed with exit status %d", result->status);
  return str_format("%.*s", (int)length, text);
}

Running run_nix_file_start(const char *file, const NixArg *args, size_t count) {
  char *path = str_format("%s/%s", NIXQUERY_NIX_DIR, file);
  const char *const fixed[] = {
    "nix-instantiate", "--option", "extra-experimental-features", "nix-command flakes", "--eval", "--raw", path,
  };
  size_t length = sizeof fixed / sizeof *fixed;
  const char **argv = arena_alloc(length + 3 * count + 1, sizeof *argv);
  memcpy(argv, fixed, sizeof fixed);
  for (size_t i = 0; i < count; i++) {
    argv[length++] = "--argstr";
    argv[length++] = args[i].name;
    argv[length++] = args[i].value;
  }
  argv[length] = NULL;
  /* Unfree packages have no store path unless they are allowed. */
  return start((char *const *)argv, true);
}

char *run_nix_file_finish(const Running *running, const Watcher *watcher, char **error) {
  RunResult result = run_finish(running, watcher);
  char *text = result.status == 0 ? str_copy(result.out) : NULL;
  if (text) str_clean(text, "\t\n"); /* descriptions can contain anything */
  if (!text) *error = run_nix_error(&result);
  run_result_free(&result);
  return text;
}

char *run_nix_file(const char *file, const NixArg *args, size_t count, char **error) {
  Running running = run_nix_file_start(file, args, count);
  return run_nix_file_finish(&running, NULL, error);
}
