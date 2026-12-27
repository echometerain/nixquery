/* set_key FOLDER KEY VALUE: changes one entry of an index, for commands.sh. */
#include "db.h"

int main(int argc, char **argv) {
  Db *db;
  if (argc != 4 || db_open(&db, argv[1]) != DB_OK) return 1;
  db_put(db, argv[2], argv[3]);
  int code = db_commit(db) ? 0 : 1;
  db_close(db);
  return code;
}
