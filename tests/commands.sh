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
is "list --deps" "$out" "openssl${t}3.0.18${t}dependency
openssl${t}3.5.1${t}dependency"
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

section "search"
summary="Utility that combines the usability of The Silver Searcher with the raw speed of grep"
replacer="Interactive replacer for ripgrep that makes it easy to find and replace across files"
run search ripgrep
is "search, piped" "$out" "ripgrep${t}15.2.0${t}installed${t}$summary
repgrep${t}0.17.1${t}${t}$replacer"
is "search exit code" "$code" 0
is "search, piped, says nothing else" "$err" ""
run_tty search ripgrep
is "search on a terminal" "$out" "ripgrep   15.2.0   [installed]
  Utility that combines the usability of The Silver Searche…
repgrep   0.17.1
  Interactive replacer for ripgrep that makes it easy to fi…"
run search FIREFOX beta
is "search: every word" "$out" "firefox-beta${t}163.0${t}${t}Web browser built from Firefox Beta source tree"
run search emacs
is "search: sets do not match by set name" "$out" "emacsPackages.emacs-extra${t}2.0${t}${t}Extras for Emacs"
run search emacspackages.ben
is "search: a dotted word" "$out" "emacsPackages.benchstat${t}1.0${t}${t}Compare benchmarks"
run search emacspakages.ben
is "search: a typo in a set" "$out" "emacsPackages.benchstat${t}1.0${t}${t}Compare benchmarks"
run search node.js
is "search: a dot that names no set" "$out" "nodejs${t}24.1${t}${t}Event-driven I/O framework for the V8 JavaScript engine, node.js"
run search 'zen-browser#'
is "search: a flake input" "$out" "zen-browser#twilight${t}1.28t${t}${t}Private web browser"
run search calculator
is "search: installed from a flake input" "$out" "gnome-calculator${t}49.1${t}${t}Application that solves mathematical equations
tools#calc${t}49.1${t}installed${t}Calculator from another flake"

run search widget
is "search, piped, is not cut" "$(echo "$out" | wc -l | tr -d ' ')" 25
run_tty search widget
is "search on a terminal stops at 20" "$(echo "$out" | grep -c '^widget')" 20
is "search says how many are left" "$err" "5 more; use --all or --limit N"
run_tty search widget --all
is "search --all" "$(echo "$out" | grep -c '^widget')" 25
is "search --all leaves nothing" "$err" ""
run search --limit 3 widget
is "search --limit" "$out" "widget-01${t}1.0${t}${t}A widget
widget-02${t}1.0${t}${t}A widget
widget-03${t}1.0${t}${t}A widget"
for limit in 0 -1 x 3x ''; do
  run search widget --limit "$limit"
  is "search --limit '$limit'" "$out$code" 2
done

run search requests
is "search: duplicates are merged" "$out" "python312Packages.requests${t}2.31.0${t}${t}HTTP library for Python
python3Packages.requests${t}2.32.5${t}${t}HTTP library for Python"
run search python314Packages.requests
is "search: a dotted word finds its own set" "$out" "python314Packages.requests${t}2.32.5${t}${t}HTTP library for Python"
run search packages.requests
is "search: not part of a set name" "$out$code" 1

run search firefx
is "search: typo" "$out" "firefox${t}162.0.1${t}installed${t}Web browser built from Firefox source tree"
is "search: typo, note" "$err" 'No match for "firefx". Similar names:'
is "search: typo, exit code" "$code" 0
run search qqqqqqqq
is "search: nothing" "$out$code" 1
is "search: nothing, message" "$err" 'n$: no package matches "qqqqqqqq"'

run search 'c++'
is "search: c++" "$out" "libsigcxx${t}3.6${t}${t}Typesafe callback system"
run search '['
is "search: [" "$out" "brackets${t}1.0${t}${t}Editor [discontinued] for *"
run search '*'
is "search: *" "$out" "brackets${t}1.0${t}${t}Editor [discontinued] for *"
run search ''
is "search: empty word" "$out$code" 2
run search rip ''
is "search: one empty word" "$out$code" 2
run search
is "search: no word" "$out$code" 2

section "an old index"
index=$XDG_CACHE_HOME/nixquery/index
updated_ago() { "$set_key" "$index" meta:updated $(($(date +%s) - $1)); }
day=86400
run search cowsay
fresh=$out
updated_ago $((5 * day - 60))
run search cowsay
is "search: not yet 5 days old" "$err" ""
updated_ago $((5 * day + 60))
run search cowsay
is "search: just over 5 days, piped" "$err" 'n$: warning: index was last updated 5 days ago; run: n$'
is "search: a warning does not change the results" "$out$code" "${fresh}0"
updated_ago $((12 * day + 60))
run_tty search cowsay
is "search: 12 days, on a terminal" "$err" 'n$: warning: index was last updated 12 days ago; run: n$'
run search qqqqqqqq
has_text "search: warned when nothing is found" "$err" "12 days ago"
is "search: warned, exit code" "$code" 1
run list cowsay
is "list does not warn about age" "$err" ""
run_tty has rg
is "has does not warn about age" "$err" ""
updated_ago 0

section "search without an index"
mv "$XDG_CACHE_HOME/nixquery" "$base/kept"
run search ripgrep
is "search without an index" "$out$code" 2
is "search without an index, message" "$err" 'n$: no index yet; run: n$'
mv "$base/kept" "$XDG_CACHE_HOME/nixquery"

section "info"
run info ripgrep
is "info" "$out" "name${t}ripgrep
version${t}15.2.0
description${t}Utility that searches
homepage${t}https://example.org/ripgrep
licence${t}Unlicense OR MIT
command${t}rg
from${t}nixpkgs
installed${t}yes, by hand"
run info firefox
is "info: another version is installed" "$out" "name${t}firefox
version${t}164.0
description${t}Web browser
from${t}nixpkgs
installed${t}yes, by hand
installed version${t}163.0"
run info 'zen-browser#twilight'
is "info: a flake input" "$out" "name${t}zen-browser#twilight
version${t}1.28t
description${t}Private web browser
from${t}flake input zen-browser
installed${t}no"
run_tty info hello
is "info on a terminal" "$out" "name          hello
version       2.12
description   Friendly greeting
from          nixpkgs
installed     no"
run info ripgrpe
is "info: unknown" "$out$code" 1
is "info: suggests" "$err" 'n$: no package "ripgrpe"; similar names: ripgrep'
run info 'x"${y}'
is "info: odd input" "$out$code" 1
is "info: odd input, message" "$err" 'n$: no package "x"${y}"'
export STUB_FAIL=info-ripgrep
run info ripgrep
unset STUB_FAIL
is "info: Nix fails" "$out$code" 2
is "info: Nix's reason" "$err" 'n$: info-ripgrep failed'
run info
is "info without a package" "$code" 2

section "deps"
export STUB_LOG=$base/log
run deps ripgrep
is "deps: itself is left out" "$out" "openssl${t}3.5.1${t}dependency"
is "deps: installed, so no download" "$(grep -c -- '--store' "$STUB_LOG")" 0
rm "$STUB_LOG"
run deps hello
is "deps: not installed" "$out" "glibc${t}2.42${t}dependency"
is "deps: asks the cache" "$(grep -c -- '--store https://cache.nixos.org' "$STUB_LOG")" 1
unset STUB_LOG
run deps cowsay
is "deps: none" "$out$code" 1
is "deps: none, message" "$err" 'n$: cowsay needs no other packages'
run deps ripgrpe
is "deps: unknown" "$err$code" 'n$: no package "ripgrpe"; similar names: ripgrep1'
run deps 'zen-browser#twilight'
is "deps: not in the cache" "$out$code" 2

section "used-by"
run used-by openssl
is "used-by a dependency" "$out" "curl${t}8.17.0${t}
ripgrep${t}15.2.0${t}"
run used-by curl
is "used-by: nothing" "$out$code" 1
is "used-by: nothing, message" "$err" 'n$: no installed package needs curl'
run used-by nosuch
is "used-by: unknown" "$out$code" 1
is "used-by: unknown, message" "$err" 'n$: nothing installed contains "nosuch"'

section "config"
run config
is "config" "$out" "flake${t}/config${t}
nixpkgs${t}nixpkgs${t}default"
run_tty config
is "config on a terminal" "$out" "flake     /config
nixpkgs   nixpkgs   (default)"
run config --flake /missing
is "config: a bad value" "$out$code" 2
is "config: a bad value, message" "$err" "n\$: cannot use /missing: path '/missing' does not exist"
is "config: a bad value changes nothing" "$(cat "$settings")" "flake=/config"
run config --nixpkgs github:x/y --flake /missing
is "config: one bad value changes nothing" "$code$(cat "$settings")" "2flake=/config"
mkdir -p "$HOME/dotfiles"
run_tty config --flake '~/dotfiles'
is "config --flake" "$out" "flake   $HOME/dotfiles"
is "config: what to do next" "$err" 'Run n$ to update the index.'
is "config --flake is saved" "$(cat "$settings")" "flake=$HOME/dotfiles"
run config --flake /other --nixpkgs github:x/y
is "config: both" "$out" "flake${t}/other${t}
nixpkgs${t}github:x/y${t}"
is "config, piped, has no hints" "$err" ""
run_tty list ripgrep
is "a changed setting: hint" "$err" 'index is out of date; run: n$'
is "a changed setting: still works" "$out$code" "ripgrep   15.2.00"
run list ripgrep
is "a changed setting: no hint when piped" "$err" ""
run config --nixpkgs default --flake /config
is "config: default restores" "$out" "flake${t}/config${t}
nixpkgs${t}nixpkgs${t}default"
is "config: default is not stored" "$(cat "$settings")" "flake=/config"
run config --flake default
is "config: --flake default" "$(cat "$settings")" ""
echo "flake=/config" > "$settings"
run config --flake ''
is "config: an empty value" "$code" 2
run config something
is "config: a stray word" "$code" 2
printf 'flake=/config\nflake=/config\nhttp://x\n' > "$settings"
run config
is "config: odd lines are ignored" "$code" 0
echo "flake=/config" > "$settings"

section "aliases"
same() { # ALIAS NAME ARGUMENT
  run "$1" "$3"; alias_result=$code$out$err
  run "$2" "$3"
  is "$1 is $2" "$alias_result" "$code$out$err"
}
same show info ripgrep
same provides has rg
same depends deps ripgrep
same rdepends used-by openssl

section "updating"
rm -f "$base/log"
export STUB_LOG=$base/log
run --if-needed
is "--if-needed does nothing" "$code$out$err" 0
run update --if-needed
is "update --if-needed" "$code$out$err" 0
[ -e "$STUB_LOG" ] && is "--if-needed does not run Nix" "$(cat "$STUB_LOG")" ""
run update
is "update" "$code$out" 0
unset STUB_LOG
has_text "the summary: packages" "$err" "Packages             45 + 3 in extra sets"
has_text "the summary: flake inputs" "$err" "Flake inputs         2"
has_text "the summary: installed" "$err" "Installed            12, 4 chosen by hand"
has_text "the summary: time" "$err" "Index updated in "
run update ripgrep
is "update takes no package" "$code" 2

section "help and errors"
run --help
is "--help" "$code$err" 0
for word in list search info has deps used-by path config --if-needed; do has_text "--help: $word" "$out" "$word"; done
case $out in *rdepends*|*'n$ provides'*) is "--help does not list aliases" "$out" "" ;; esac
help=$out
run search --help
is "search --help" "$out$code" "${help}0"
run --version
is "--version" "$out$code" "nixquery 0.1.00"
run install x
is "an unknown command" "$out$code" 2
is "an unknown command: help on stderr" "$err" "n\$: unknown command \"install\"

$help"
run ''
is "an empty command" "$code" 2
run --nonsense
is "an unknown option" "$out$code" 2

old_path=$PATH
mkdir "$base/tools"
for tool in cat; do ln -s "$(command -v $tool)" "$base/tools/$tool"; done
PATH=$base/tools
for command in '' 'list' 'info ripgrep' 'has rg' 'path jq' 'deps hello' 'used-by jq' 'config --flake /x'; do
  # shellcheck disable=SC2086
  run $command
  is "without Nix: $command" "$out$code" 2
  has_text "without Nix, message: $command" "$err" 'Nix was not found; is it installed and on your PATH?'
done
run search cowsay
is "search needs no Nix" "$code" 0
PATH=$old_path

section "end"
exit 0
