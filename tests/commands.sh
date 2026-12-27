#!/bin/sh
# commands.sh N SET_KEY: runs the built n$ (N) against a fake store and compares its output.
set -u
n=$1 set_key=$2
base=$(mktemp -d) && base=$(cd "$base" && pwd -P)
trap 'rm -rf "$base"' EXIT
"$TEST_DIR/fake-store.sh" "$base" || exit 1

export HOME="$base/home" USER=tester PATH="$TEST_DIR/stub:$PATH" NO_COLOR=1 COLUMNS=60
export XDG_CACHE_HOME="$base/cache" XDG_CONFIG_HOME="$base/config" NIX_STORE_DIR="$base/store"
system_and_user="$base/profiles/system::$base/profiles/user"
export NIXQUERY_PROFILES="$system_and_user"
unset NIXQUERY_TTY STUB_FAIL STUB_LOG
mkdir -p "$HOME" "$XDG_CONFIG_HOME/nixquery"
settings=$XDG_CONFIG_HOME/nixquery/config
echo "flake=/config" > "$settings"

failures=0
hash=000000000000000000000000000000
t=$(printf '\t')

# run ARGUMENT...: sets out, err and code
run() {
  "$n" "$@" > "$base/out" 2> "$base/err"
  code=$?
  out=$(cat "$base/out") err=$(cat "$base/err")
}
run_tty() { export NIXQUERY_TTY=1; run "$@"; unset NIXQUERY_TTY; }
is() { # WHAT ACTUAL EXPECTED
  [ "$2" = "$3" ] && return
  failures=$((failures + 1))
  printf 'FAILED: %s\n--- expected\n%s\n--- actual\n%s\n' "$1" "$3" "$2" >&2
}
has_text() { # WHAT TEXT PART
  case $2 in *"$3"*) return ;; esac
  failures=$((failures + 1))
  printf 'FAILED: %s\n--- expected to contain\n%s\n--- actual\n%s\n' "$1" "$3" "$2" >&2
}
section() { [ $failures -eq 0 ] || { echo "stopping before: $1" >&2; exit 1; }; }

section "list, path and has without an index"
run list 'jq'
is "list without an index" "$out" "jq${t}1.7${t}
jq${t}1.8.2${t}"
run path jq
is "path without an index" "$out" "$NIX_STORE_DIR/${hash}10-jq-1.8.2-bin"
run has rg
is "has without an index" "$out" "ripgrep${t}15.2.0${t}bin/rg${t}"
run list --manual
has_text "list --manual without an index says why" "$err" "no index yet; run: n\$"
is "list --manual still lists nix profile packages" "$out" "cowsay${t}3.8.4${t}manual
firefox${t}163.0${t}manual"

section "list"
run
is "update" "$code" 0
run list
is "list, piped" "$out" "coreutils-full${t}9.12${t}automatic
cowsay${t}3.8.4${t}manual
curl${t}8.17.0${t}manual
firefox${t}162.0.1${t}automatic
firefox${t}163.0${t}manual
htop${t}3.4.1${t}automatic
jq${t}1.7${t}automatic
jq${t}1.8.2${t}automatic
nixos-enter${t}${t}automatic
procps${t}4.0.7${t}automatic
ripgrep${t}15.2.0${t}manual
tools#calc${t}49.1${t}automatic"
is "list exit code" "$code" 0
is "list, piped, has no hints" "$err" ""
run_tty list 'c*'
is "list on a terminal" "$out" "coreutils-full   9.12     automatic
cowsay           3.8.4
curl             8.17.0"
run_tty list calculator
is "list finds the pname too" "$out" "tools#calc   49.1   automatic"
run list --manual
is "list --manual" "$out" "cowsay${t}3.8.4${t}manual
curl${t}8.17.0${t}manual
firefox${t}163.0${t}manual
ripgrep${t}15.2.0${t}manual"
is "list --manual has nothing to explain" "$err" ""
manual=$out
run list --manual-installed
is "list --manual-installed" "$out" "$manual"
run list --installed RIP
is "list --installed ignores case" "$out" "ripgrep${t}15.2.0${t}manual"
run list --deps openssl
is "list --deps" "$out" "openssl${t}3.5.1${t}dependency"
run list openssl
is "list without --deps" "$out$code" 1
run list a b
is "list with two patterns" "$code" 2
run list --nonsense
is "list with an unknown option" "$code" 2

export STUB_FAIL=system
"$set_key" "$XDG_CACHE_HOME/nixquery/index" meta:flake /elsewhere
run
unset STUB_FAIL
is "update without a configuration" "$code" 0
run list ripgrep
is "no mark when it is not known" "$out" "ripgrep${t}15.2.0${t}"
run list --manual
has_text "list --manual says why" "$err" "/config could not be read"
run

section "path"
run path jq
is "path: the output with bin" "$out" "$NIX_STORE_DIR/${hash}10-jq-1.8.2-bin"
run path jq --output man
is "path --output" "$out" "$NIX_STORE_DIR/${hash}11-jq-1.8.2-man"
run path ripgrep --output out
is "path --output out" "$out" "$NIX_STORE_DIR/${hash}12-ripgrep-15.2.0"
run path ripgrep --output man
is "path: no such output" "$out$code" 1
run path nosuch
is "path: not installed" "$out$code" 1
has_text "path: not installed, message" "$err" "nosuch"
run path firefox
is "path: the attribute, chosen by hand" "$out" "$NIX_STORE_DIR/${hash}20-firefox-163.0"
has_text "path: names the other" "$err" "${hash}13-firefox-162.0.1"
is "path: exit code" "$code" 0
run path gnome-calculator
is "path by pname" "$out" "$NIX_STORE_DIR/${hash}18-gnome-calculator-49.1"
run path 'tools#calc'
is "path by attribute" "$out" "$NIX_STORE_DIR/${hash}18-gnome-calculator-49.1"
run path Ripgrep
is "path is exact" "$out$code" 1
run path
is "path without a package" "$code" 2

section "has"
run_tty has uptime
is "has: hidden copies" "$out" "coreutils-full   9.12    bin/uptime
procps           4.0.7   bin/uptime   hidden"
run has uptime
is "has, piped" "$out" "coreutils-full${t}9.12${t}bin/uptime${t}
procps${t}4.0.7${t}bin/uptime${t}hidden"
run has .rg-wrapped
is "has: internal files" "$out$code" 1
is "has: nothing found" "$err" 'n$: no installed package provides ".rg-wrapped"'
run has calculator
is "has: part of a desktop entry" "$out" "tools#calc${t}49.1${t}share/applications/org.gnome.Calculator.desktop${t}"
run has org.gnome.Calculator
is "has: desktop entry" "$out" "tools#calc${t}49.1${t}share/applications/org.gnome.Calculator.desktop${t}"
run has org.gnome.Calculator.desktop
is "has: desktop entry file" "$out" "tools#calc${t}49.1${t}share/applications/org.gnome.Calculator.desktop${t}"
run has htop
is "has: a folder that is a link" "$out" "htop${t}3.4.1${t}bin/htop${t}"
run has openssl
is "has: not for dependencies" "$out$code" 1
run has ../bin/rg
is "has: not a path" "$out$code" 1
run has nosuch
is "has: a missing file in a linked folder" "$out$code" 1
run has ''
is "has: empty name" "$code" 2
# ripgrep in a user profile that comes first in PATH
mkdir -p "$NIX_STORE_DIR/${hash}06-profile/bin" "$NIX_STORE_DIR/${hash}50-ripgrep-16.0/bin"
echo program > "$NIX_STORE_DIR/${hash}50-ripgrep-16.0/bin/rg"
ln -s "$NIX_STORE_DIR/${hash}50-ripgrep-16.0/bin/rg" "$NIX_STORE_DIR/${hash}06-profile/bin/rg"
echo "${hash}50-ripgrep-16.0" > "$NIX_STORE_DIR/.refs/${hash}06-profile"
: > "$NIX_STORE_DIR/.refs/${hash}50-ripgrep-16.0"
ln -s "$NIX_STORE_DIR/${hash}06-profile" "$base/profiles/mine"
NIXQUERY_PROFILES="$base/profiles/system::$base/profiles/mine"
old_path=$PATH PATH="$PATH:$base/profiles/mine/bin:$base/profiles/system/bin"
run has rg
is "has: the first in PATH is used" "$out" "ripgrep${t}16.0${t}bin/rg${t}
ripgrep${t}15.2.0${t}bin/rg${t}hidden"
PATH=$old_path NIXQUERY_PROFILES=$system_and_user

section "end"
exit 0
