#ifndef COMMANDS_H
#define COMMANDS_H

#include "config.h"
#include "ui.h"

typedef struct {
  Ui ui;
  Config config;
} App;

/* One function per command. argv[0] is the command's name. Each returns the exit
 * code: 0 found, 1 nothing found, 2 error. */
int command_list(const App *app, int argc, char **argv);
int command_search(const App *app, int argc, char **argv);
int command_path(const App *app, int argc, char **argv);
int command_has(const App *app, int argc, char **argv);
int command_info(const App *app, int argc, char **argv);
int command_deps(const App *app, int argc, char **argv);
int command_used_by(const App *app, int argc, char **argv);
int command_config(const App *app, int argc, char **argv);
int command_update(const App *app, int argc, char **argv);

#endif
