#include <stdio.h>
#include <string.h>

#include "config.h"
#include "update.h"

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--version") == 0) {
    puts("nixquery " NIXQUERY_VERSION);
    return 0;
  }
  Config config = config_load();
  return update_index(&config, false);
}
