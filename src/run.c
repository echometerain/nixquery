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

enum { NOT_FOUND = 127, READ_SIZE = 65536 };

typedef struct {
  char *text;
  size_t length, capacity;
} Buffer;

/* Reads what is available. False at the end of the stream. */
static bool buffer_read(Buffer *buffer, int file) {
  if (buffer->capacity - buffer->length < READ_SIZE) {
    buffer->capacity = 2 * buffer->capacity + READ_SIZE;
    buffer->text = mem_resize(buffer->text, buffer->capacity, 1);
  }
  ssize_t count = read(file, buffer->text + buffer->length, READ_SIZE);
  if (count > 0) buffer->length += (size_t)count;
  return count > 0 || (count < 0 && errno == EINTR);
}

static char *buffer_text(Buffer *buffer) {
  if (!buffer->text) return str_copy("");
  buffer->text[buffer->length] = '\0'; /* mem_resize keeps a spare byte */
  return buffer->text;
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

static RunResult run_with(char *const argv[], bool allow_unfree) {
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

  /* Both at once: a program that fills one pipe would otherwise wait forever. */
  Buffer buffers[2] = {{0}, {0}};
  struct pollfd files[2] = {{.fd = out[0], .events = POLLIN}, {.fd = error[0], .events = POLLIN}};
  while (files[0].fd >= 0 || files[1].fd >= 0) {
    if (poll(files, 2, -1) < 0) continue;
    for (int i = 0; i < 2; i++) {
      if (files[i].fd < 0 || !files[i].revents) continue;
      if (buffer_read(&buffers[i], files[i].fd)) continue;
      close(files[i].fd);
      files[i].fd = -1;
    }
  }

  int status = 0;
  while (waitpid(child, &status, 0) < 0 && errno == EINTR) continue;
  return (RunResult){
    .status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status),
    .out = buffer_text(&buffers[0]),
    .error = buffer_text(&buffers[1]),
  };
}

RunResult run(char *const argv[]) {
  return run_with(argv, false);
}

void run_result_free(RunResult *result) {
  free(result->out);
  free(result->error);
}

char *run_nix_error(const RunResult *result) {
  if (result->status == NOT_FOUND) return str_copy("Nix was not found; is it installed and on your PATH?");
  const char *text = result->error;
  for (const char *next = text; (next = strstr(next, "error:"));) text = next += strlen("error:");
  while (isspace((unsigned char)*text)) text++;
  size_t length = strlen(text);
  while (length && isspace((unsigned char)text[length - 1])) length--;
  if (length == 0) return str_format("Nix failed with exit status %d", result->status);
  return str_format("%.*s", (int)length, text);
}

char *run_nix_file(const char *file, const NixArg *args, size_t count, char **error) {
  char *path = str_format("%s/%s", NIXQUERY_NIX_DIR, file);
  const char *const fixed[] = {
    "nix-instantiate", "--option", "extra-experimental-features", "nix-command flakes", "--eval", "--raw", path,
  };
  size_t length = sizeof fixed / sizeof *fixed;
  const char **argv = mem_resize(NULL, length + 3 * count + 1, sizeof *argv);
  memcpy(argv, fixed, sizeof fixed);
  for (size_t i = 0; i < count; i++) {
    argv[length++] = "--argstr";
    argv[length++] = args[i].name;
    argv[length++] = args[i].value;
  }
  argv[length] = NULL;
  /* Unfree packages have no store path unless they are allowed. */
  RunResult result = run_with((char *const *)argv, true);
  free(argv);
  free(path);
  if (result.status == 0) {
    free(result.error);
    return result.out;
  }
  *error = run_nix_error(&result);
  run_result_free(&result);
  return NULL;
}
