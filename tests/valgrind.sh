#!/bin/sh
# valgrind.sh TEST ARGUMENT...: runs a test under valgrind; for commands.sh, only the n$ in it.
check="valgrind --quiet --error-exitcode=99 --leak-check=full"
case $1 in
  *.sh) CHECK_WITH="$(command -v valgrind) ${check#* }" exec "$@" ;;
  *) exec $check "$@" ;;
esac
