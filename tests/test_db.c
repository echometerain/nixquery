#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "db.h"
#include "str.h"
#include "test.h"

static bool exists(const char *path) {
  struct stat info;
  return stat(path, &info) == 0;
}

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void collect(const char *key, const char *value, void *context) {
  StrList *list = context;
  char *line = str_format("%s=%s", key, value);
  list_add(list, line);
  free(line);
}

static void write_one(const char *folder, const char *key, const char *value) {
  Db *db;
  CHECK(db_create(&db, folder) == DB_OK);
  db_put(db, key, value);
  CHECK(db_commit(db));
  db_close(db);
}

static void check_value(const char *folder, const char *key, const char *expected) {
  Db *db;
  DbStatus status = db_open(&db, folder);
  CHECK(status == DB_OK);
  if (status != DB_OK) return;
  char *value = db_get(db, key);
  if (expected) CHECK_STR(value, expected);
  else CHECK(value == NULL);
  free(value);
  db_close(db);
}

static void test_read_and_write(const char *folder) {
  Db *db;
  CHECK(db_create(&db, folder) == DB_OK);
  db_put(db, "pkg:b", "2");
  db_put(db, "pkg:a", "1");
  db_put(db, "pkh:c", "3");
  db_put(db, "path:x", "");
  CHECK(db_commit(db));
  db_close(db);

  check_value(folder, "pkg:a", "1");
  check_value(folder, "path:x", "");
  check_value(folder, "pkg:", NULL);

  StrList seen = {0};
  CHECK(db_open(&db, folder) == DB_OK);
  db_each(db, "pkg:", collect, &seen);
  db_close(db);
  CHECK(seen.count == 2);
  if (seen.count == 2) {
    CHECK_STR(seen.items[0], "pkg:a=1");
    CHECK_STR(seen.items[1], "pkg:b=2");
  }
  list_free(&seen);
}

/* A child opens the database while this process holds it for `seconds`. */
static void test_busy(const char *folder, double seconds, DbStatus expected) {
  int ready[2];
  CHECK(pipe(ready) == 0);
  pid_t child = fork();
  if (child == 0) {
    char byte;
    if (read(ready[0], &byte, 1) != 1) _exit(99);
    double start = now();
    Db *db;
    DbStatus status = db_open(&db, folder);
    double waited = now() - start;
    if (status == DB_OK) db_close(db);
    if (status == DB_BUSY && (waited < 1.8 || waited > 5)) _exit(98);
    _exit((int)status);
  }
  Db *db;
  CHECK(db_open(&db, folder) == DB_OK);
  CHECK(write(ready[1], "x", 1) == 1);
  struct timespec pause = {(time_t)seconds, (long)((seconds - (double)(time_t)seconds) * 1e9)};
  nanosleep(&pause, NULL);
  db_close(db);
  int status;
  waitpid(child, &status, 0);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == (int)expected);
  close(ready[0]);
  close(ready[1]);
}

int main(void) {
  char base[] = "/tmp/nixquery-db-XXXXXX";
  CHECK(mkdtemp(base) != NULL);
  char *folder = str_format("%s/index", base);
  char *new_folder = str_format("%s/index.new", base);
  char *old_folder = str_format("%s/index.old", base);
  Db *db;

  CHECK(db_open(&db, folder) == DB_MISSING);
  CHECK(!exists(folder));

  test_read_and_write(folder);
  test_busy(folder, 3.5, DB_BUSY);
  test_busy(folder, 0.5, DB_OK);

  /* Creating over leftovers gives an empty database. */
  write_one(new_folder, "left", "over");
  write_one(new_folder, "pkg:new", "yes");
  check_value(new_folder, "left", NULL);

  /* Creating over an open one is refused. */
  CHECK(db_open(&db, new_folder) == DB_OK);
  Db *second;
  CHECK(db_create(&second, new_folder) == DB_BUSY);
  db_close(db);

  CHECK(db_replace(new_folder, folder) == DB_OK);
  check_value(folder, "pkg:new", "yes");
  check_value(folder, "pkg:a", NULL);
  CHECK(!exists(new_folder) && !exists(old_folder));

  /* The first index, and one after a swap that was killed halfway. */
  CHECK(rename(folder, old_folder) == 0);
  write_one(new_folder, "pkg:again", "yes");
  CHECK(db_replace(new_folder, folder) == DB_OK);
  check_value(folder, "pkg:again", "yes");
  CHECK(!exists(old_folder));

  char *command = str_format("rm -r '%s'", base);
  CHECK(system(command) == 0);
  free(command);
  free(folder);
  free(new_folder);
  free(old_folder);
  return TEST_RESULT();
}
