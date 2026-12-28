#include <stdio.h>
#include <string.h>

#include "commands.h"
#include "str.h"

typedef int Function(const App *app, int argc, char **argv);

typedef struct {
  const char *name, *arguments;
  Function *function;
  const char *help;
} Command;

static const Command commands[] = {
  {"list", "[--manual] [--deps] [PATTERN]", command_list, "List installed packages; arrange with --size, --set, --source"},
  {"search", "[--all] [--limit N] [--update] WORD...", command_search, "Search all available packages"},
  {"info", "PACKAGE", command_info, "Show package details"},
  {"has", "NAME", command_has, "Find what provides a command or desktop entry"},
  {"deps", "PACKAGE", command_deps, "Show what a package needs"},
  {"deps-on", "PACKAGE", command_deps_on, "Show what depends on a package"},
  {"path", "PACKAGE [--output NAME]", command_path, "Print an installed package's store path"},
  {"config", "[--flake FLAKE] [--nixpkgs FLAKE]", command_config, "Show or change settings"},
};
enum { COMMAND_COUNT = sizeof commands / sizeof *commands };

static void print_help(FILE *file) {
  fputs("Blazingly fast 🚀 Nix package search\n\n", file);
  for (int i = 0; i < COMMAND_COUNT; i++) {
    const Command *command = &commands[i];
    char usage[80];
    snprintf(usage, sizeof usage, "n$ %s %s", command->name, command->arguments);
    fprintf(file, "  %-50s %s\n", usage, command->help);
  }
  fputs("\nOther options: --help, --version. More: man 'n$'\n"
        "In fish, type nqr instead of n$.\n", file);
}

static const Command *find_command(const char *name) {
  for (int i = 0; i < COMMAND_COUNT; i++) {
    if (strcmp(commands[i].name, name) == 0) return &commands[i];
  }
  return NULL;
}

/* The exit code: an error if the output could not be written, for example to a full disk. */
static int finish(int code) {
  if (fflush(stdout) == 0 && !ferror(stdout)) return code;
  ui_error("cannot write the output");
  return 2;
}

int main(int argc, char **argv) {
  const char *last = argc > 1 ? argv[argc - 1] : "";
  const Command *command = argc > 1 ? find_command(argv[1]) : NULL;
  if (argc == 1 || ((argc == 2 || (argc == 3 && command)) && strcmp(last, "--help") == 0)) {
    print_help(stdout);
    return finish(0);
  }
  if (argc == 2 && strcmp(last, "--version") == 0) {
    puts("nixquery " NIXQUERY_VERSION);
    return finish(0);
  }
  if (!command) {
    fprintf(stderr, "n$: unknown command \"%s\"\n\n", argv[1]);
    print_help(stderr);
    return 2;
  }
  App app = {.ui = ui_start(), .config = config_load()};
  int code = command->function(&app, argc - 1, argv + 1);
  arena_free();
  return finish(code);
}
