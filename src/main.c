#include <stdio.h>
#include <string.h>

#include "commands.h"

typedef int Function(const App *app, int argc, char **argv);

typedef struct {
  const char *name, *alias; /* alias: apt's name for it, or NULL */
  const char *arguments;
  Function *function;
  const char *help;
} Command;

static const Command commands[] = {
  {"", "update", "[--if-needed]", command_update, "Update the index"},
  {"list", NULL, "[--manual] [--deps] [PATTERN]", command_list, "List installed packages"},
  {"search", NULL, "[--all] [--limit N] WORD...", command_search, "Search all available packages"},
  {"info", "show", "PACKAGE", command_info, "Show a package's details"},
  {"has", "provides", "NAME", command_has, "Find what provides a command or desktop entry"},
  {"deps", "depends", "PACKAGE", command_deps, "Show what a package needs"},
  {"used-by", "rdepends", "PACKAGE", command_used_by, "Show the installed packages that need it"},
  {"path", NULL, "PACKAGE [--output NAME]", command_path, "Print an installed package's store path"},
  {"config", NULL, "[--flake FLAKE] [--nixpkgs FLAKE]", command_config, "Show or change settings"},
};
enum { COMMAND_COUNT = sizeof commands / sizeof *commands };

static void print_help(FILE *file) {
  fputs("Lists, searches and explains Nix packages. It never changes them.\n\n", file);
  for (int i = 0; i < COMMAND_COUNT; i++) {
    const Command *command = &commands[i];
    char usage[80];
    snprintf(usage, sizeof usage, "n$ %s%s%s", command->name, *command->name ? " " : "", command->arguments);
    fprintf(file, "  %-45s %s\n", usage, command->help);
  }
  fputs("\nOther options: --help, --version. More: man 'n$'\n", file);
}

static const Command *find_command(const char *name) {
  for (int i = 0; i < COMMAND_COUNT; i++) {
    const Command *command = &commands[i];
    if (strcmp(command->name, name) == 0 || (command->alias && strcmp(command->alias, name) == 0)) return command;
  }
  return NULL;
}

int main(int argc, char **argv) {
  const char *last = argc > 1 ? argv[argc - 1] : "";
  if (argc <= 3 && strcmp(last, "--help") == 0) {
    print_help(stdout);
    return 0;
  }
  if (argc == 2 && strcmp(last, "--version") == 0) {
    puts("nixquery " NIXQUERY_VERSION);
    return 0;
  }
  /* "n$" and "n$ --if-needed" update the index. */
  bool named = argc > 1 && argv[1][0] != '-';
  const Command *command = named && *argv[1] ? find_command(argv[1]) : named ? NULL : &commands[0];
  if (!command) {
    fprintf(stderr, "n$: unknown command \"%s\"\n\n", argv[1]);
    print_help(stderr);
    return 2;
  }
  App app = {.ui = ui_start(), .config = config_load()};
  int code = command->function(&app, argc - named, argv + named);
  config_free(&app.config);
  return code;
}
