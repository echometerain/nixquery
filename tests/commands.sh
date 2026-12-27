#!/bin/sh
# commands.sh N PACK: runs the built n$ (N) against a fake store and compares its output.
set -u
n=$1 pack=$2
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

# The published package lists, and the version of the running NixOS
releases=$base/releases release=nixos/26.11/nixos-26.11.3221.1fbe61b5b277
export NIXQUERY_RELEASES="file://$releases" NIXQUERY_VERSION_FILE="$base/version"
echo 26.11.20261220.1fbe61b > "$NIXQUERY_VERSION_FILE"
mkdir -p "$releases/files/$release"
sh "$TEST_DIR/data/make-packages.sh" published | "$pack" > "$releases/files/$release/packages.json.br" || exit 1
for place in nixos/26.11 nixos/unstable nixos/26.11-small nixos/unstable-small nixpkgs; do
  mkdir -p "$releases/listing/$place"
done
echo "<Prefix>$release/</Prefix>" > "$releases/listing/nixos/26.11/nixos-26.11"
: > "$releases/listing/nixos/unstable/nixos-26.11pre"
: > "$releases/listing/nixos/26.11-small/nixos-26.11"
: > "$releases/listing/nixos/unstable-small/nixos-26.11pre"
: > "$releases/listing/nixpkgs/nixpkgs-26.11pre"
cache=$XDG_CACHE_HOME/nixquery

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

section "path and has with nothing cached"
run path jq
is "path with nothing cached" "$out" "$NIX_STORE_DIR/${hash}10-jq-1.8.2-bin"
run has rg
is "has with nothing cached" "$out" "ripgrep${t}15.2.0${t}bin/rg${t}"
is "only list writes the installed list" "$(ls "$XDG_CACHE_HOME" 2>/dev/null)" ""

section "list when the configuration cannot be read"
export STUB_FAIL=manual
run list jq
is "list: no marks" "$out" "jq${t}1.7${t}
jq${t}1.8.2${t}"
has_text "list: says that it cannot read" "$err" "cannot read /config: manual failed"
run list --manual
has_text "list --manual says why" "$err" "/config could not be read"
is "list --manual still lists nix profile packages" "$out" "cowsay${t}3.8.4${t}manual
firefox${t}163.0${t}manual"
unset STUB_FAIL

section "list"
run list
is "list: reads the configuration once" "$err" "Reading which packages /config chooses by hand."
run list
is "list, piped" "$out" "coreutils-full${t}9.12${t}automatic
cowsay${t}3.8.4${t}manual
curl${t}8.17.0${t}manual
firefox${t}162.0.1${t}automatic
firefox${t}163.0${t}manual
gnome-calculator${t}49.1${t}automatic
htop${t}3.4.1${t}automatic
jq${t}1.7${t}automatic
jq${t}1.8.2${t}automatic
nixos-enter${t}${t}automatic
procps${t}4.0.7${t}automatic
ripgrep${t}15.2.0${t}manual"
is "list exit code" "$code" 0
listed=$out
export STUB_LOG=$base/log
run list
is "list again: the same, without Nix" "$out$err$(cat "$STUB_LOG" 2>/dev/null)" "$listed"
unset STUB_LOG
run_tty list 'c*'
is "list on a terminal" "$out" "coreutils-full   9.12     automatic
cowsay           3.8.4
curl             8.17.0"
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

# Only a profile of the user's own changes, as after nix-env or nix profile
export NIXQUERY_PROFILES="$base/profiles/system::$base/profiles/user::$base/profiles/default"
run list
is "nix-env: the list is updated without reading the configuration" "$err" ""
is "nix-env: with the same marks" "$out" "$(printf '%s\n' "$listed" "foo${t}1.0${t}automatic" | LC_ALL=C sort)"
# Another system profile, as after a rebuild
export NIXQUERY_PROFILES="$base/profiles/system"
run list cowsay
is "a rebuild: the list is updated" "$out$err" "cowsay${t}3.8.4${t}automaticReading which packages /config chooses by hand."
export NIXQUERY_PROFILES="$base/profiles/system::$base/profiles/user::$base/profiles/default" STUB_FAIL=manual
run list ripgrep
is "a rebuild: old marks are used if new ones cannot be read" "$out" "ripgrep${t}15.2.0${t}manual"
unset STUB_FAIL
NIXQUERY_PROFILES=$system_and_user
run list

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
run path Ripgrep
is "path is exact" "$out$code" 1
run path
is "path without a package" "$code" 2

section "the first search"
run search cowsay
is "the first search downloads the list" "$out" "cowsay${t}3.8.4${t}installed${t}Program which generates ASCII pictures of a cow with a message"
is "the first search says so" "$err" "Reading the packages of /config's flake inputs.
Downloading the package list of nixpkgs 1fbe61b."
run list
is "the installed list does not depend on the package list" "$out" "$listed"

section "path by attribute"
run path 'tools#calc'
is "path by attribute" "$out" "$NIX_STORE_DIR/${hash}18-gnome-calculator-49.1"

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
is "has: part of a desktop entry" "$out" "gnome-calculator${t}49.1${t}share/applications/org.gnome.Calculator.desktop${t}"
run has org.gnome.Calculator
is "has: desktop entry" "$out" "gnome-calculator${t}49.1${t}share/applications/org.gnome.Calculator.desktop${t}"
run has org.gnome.Calculator.desktop
is "has: desktop entry file" "$out" "gnome-calculator${t}49.1${t}share/applications/org.gnome.Calculator.desktop${t}"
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
python313Packages.requests${t}2.32.5${t}${t}HTTP library for Python"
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

section "updating the package list"
packages=$cache/packages.tsv
no_nix() { [ ! -e "$STUB_LOG" ] || ! grep -qE '^nix(-instantiate)? ' "$STUB_LOG"; }
export STUB_LOG=$base/log
rm -f "$STUB_LOG"
run search cowsay
result=$out
is "the same revision: nothing is updated" "$err$(no_nix || echo ran)" ""
touch -t 202001010000 "$packages"
run search cowsay
is "the same revision: its age does not matter" "$err" ""
unset STUB_LOG

echo 26.11.20270101.2222222 > "$NIXQUERY_VERSION_FILE"
run search cowsay
is "a new revision without a list: the old one is used" "$out$code" "${result}0"
has_text "a new revision without a list: says so" "$err" 'nixpkgs 2222222 has no published package list; to read it from Nix, run: n$ search --update'
has_text "a new revision without a list: warns" "$err" "the package list is not from the current nixpkgs"
new=nixos/unstable/nixos-26.11pre9.2222222abc
echo "<Prefix>$new/</Prefix>" > "$releases/listing/nixos/unstable/nixos-26.11pre"
mkdir -p "$releases/files/$new"
echo '{"packages":{"cowsay":{"pname":"cowsay","version":"4.0","meta":{}}},"version":2}' | "$pack" > "$releases/files/$new/packages.json.br"
run search cowsay
is "a new revision: updated" "$out" "cowsay${t}4.0${t}installed${t}"
is "a new revision: says so" "$err" "Downloading the package list of nixpkgs 2222222."
mv "$releases" "$base/offline"
run search cowsay
is "offline: not needed for the same revision" "$out$err" "cowsay${t}4.0${t}installed${t}"
echo 26.11.20270202.3333333 > "$NIXQUERY_VERSION_FILE"
run search cowsay
is "offline: the old list is used" "$out$code" "cowsay${t}4.0${t}installed${t}0"
has_text "offline: says so" "$err" "cannot download the package list"
run search --update cowsay
is "offline: --update keeps the old list too" "$out" "cowsay${t}4.0${t}installed${t}"
mv "$base/offline" "$releases"
run search --update cowsay
is "no published list: --update reads it from Nix" "$out" "$result"
has_text "no published list: says so" "$err" "Reading the packages of nixpkgs."
run search python3Packages.
is "read from Nix: the extra sets" "$out" "python3Packages.requests${t}2.32.5${t}${t}HTTP library for Python"
is "read from Nix for this revision: no reminder" "$err" ""
echo 26.11.20261220.1fbe61b > "$NIXQUERY_VERSION_FILE"
run search --update
is "--update alone" "$out$code" 0
has_text "--update alone: counts" "$err" "The package list has 49 packages."

section "a custom nixpkgs"
printf 'flake=/config\nnixpkgs=/my/nixpkgs\n' > "$settings"
run search cowsay
is "custom: not updated by itself" "$out" "$result"
has_text "custom: another nixpkgs" "$err" "the package list is not from the current nixpkgs"
run search --update cowsay
is "custom: --update" "$out" "$result"
has_text "custom: --update reads it" "$err" "Reading the packages of /my/nixpkgs."
reminder='To update it, run: n$ search --update'
run search cowsay
is "custom: reminder, today" "$err" "Package list last updated today. $reminder"
is "custom: the reminder does not change the results" "$out$code" "${result}0"
days_ago() { touch -t "$(date -d "$1 days ago" +%Y%m%d%H%M 2>/dev/null || date -v "-$1d" +%Y%m%d%H%M)" "$packages"; }
days_ago 1
run search cowsay
is "custom: reminder, one day" "$err" "Package list last updated 1 day ago. $reminder"
days_ago 12
run_tty search qqqqqqqq
is "custom: reminder at every search" "$err" "n\$: no package matches \"qqqqqqqq\"
Package list last updated 12 days ago. $reminder"
run list cowsay
is "custom: no reminder for the installed list" "$err" ""
export STUB_FAIL=search
run search --update cowsay
is "custom: a failed update keeps the old list" "$out" "$result"
has_text "custom: a failed update says why" "$err" "cannot read the packages of /my/nixpkgs: search failed"
unset STUB_FAIL
export STUB_FAIL="set-rPackages"
run search --update cowsay
has_text "custom: one set fails" "$err" "skipped rPackages: set-rPackages failed"
is "custom: one set fails, the rest is there" "$out" "$result"
unset STUB_FAIL

section "outside NixOS"
echo "flake=/config" > "$settings"
rm -r "$cache" "$NIXQUERY_VERSION_FILE"
run search cowsay
is "no list yet" "$out$code" 2
has_text "no list yet: what to do" "$err" 'n$: no package list yet; run: n$ search --update'
run search --update cowsay
is "outside NixOS: --update reads it from Nix" "$out" "$result"
run search cowsay
is "outside NixOS: reminder" "$err" "Package list last updated today. $reminder"
echo 26.11.20261220.1fbe61b > "$NIXQUERY_VERSION_FILE"

section "flake inputs"
mkdir -p "$HOME/flake"
echo one > "$HOME/flake/flake.lock"
echo "flake=$HOME/flake" > "$settings"
run search 'zen-browser#'
is "inputs: read" "$out" "zen-browser#twilight${t}1.28t${t}${t}Private web browser"
run search 'zen-browser#'
is "inputs: read once" "$err" ""
echo two > "$HOME/flake/flake.lock"
export STUB_FAIL=inputs
run search 'zen-browser#'
is "inputs: the old ones are used if they cannot be read" "$out" "zen-browser#twilight${t}1.28t${t}${t}Private web browser"
has_text "inputs: says so" "$err" "cannot read $HOME/flake's flake inputs: inputs failed"
run search 'zen-browser#'
is "inputs: not tried at every search" "$err" ""
unset STUB_FAIL
echo three > "$HOME/flake/flake.lock"
run search 'zen-browser#'
is "inputs: read again when flake.lock changes" "$err" "Reading the packages of $HOME/flake's flake inputs."
echo "flake=/config" > "$settings"
run search cowsay
run list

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
is "config: nothing to do" "$err" ""
is "config --flake is saved" "$(cat "$settings")" "flake=$HOME/dotfiles"
run config --flake /other --nixpkgs github:x/y
is "config: both" "$out" "flake${t}/other${t}
nixpkgs${t}github:x/y${t}"
is "config, piped, has no hints" "$err" ""
run_tty config --nixpkgs github:x/y
is "config: what to do next" "$err" 'To read its packages, run: n$ search --update'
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

section "help and errors"
run --help
is "--help" "$code$err" 0
for word in list search info has deps used-by path config --update; do has_text "--help: $word" "$out" "$word"; done
case $out in *rdepends*|*'n$ provides'*) is "--help does not list aliases" "$out" "" ;; esac
help=$out
run
is "n$ alone shows the help" "$out$err$code" "${help}0"
run update
is "there is no update command" "$out$code" 2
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
for tool in cat rm; do ln -s "$(command -v $tool)" "$base/tools/$tool"; done
PATH=$base/tools
for command in 'info ripgrep' 'deps hello' 'used-by jq' 'config --flake /x'; do
  # shellcheck disable=SC2086
  run $command
  is "without Nix: $command" "$out$code" 2
  has_text "without Nix, message: $command" "$err" 'Nix was not found; is it installed and on your PATH?'
done
run search cowsay
is "search needs no Nix" "$out$err$code" "${result}0"
run list
is "list needs no Nix" "$out$err$code" "${listed}0"
run has rg
is "has needs no Nix" "$code" 0
rm "$cache/installed.tsv"
run list
is "list without Nix or an installed list" "$out$code" 2
PATH=$old_path

section "end"
exit 0
