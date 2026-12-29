#!/bin/sh
# commands.sh N PACK: runs the built n$ (N) against a fake store and compares its output.
set -u
n=$1 pack=$2
check=${CHECK_WITH:-} # a program to run n$ with, from valgrind.sh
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
  $check "$n" "$@" > "$base/out" 2> "$base/err"
  code=$?
  out=$(cat "$base/out") err=$(cat "$base/err")
}
cut=$(command -v cut) # some tests have an empty PATH
run_list() { run list "$@"; out=$(printf "%s" "$out" | "$cut" -f 1-3); } # without the size, set and source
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

# same_with_old ARGUMENT...: an older Nix or Lix, without path-info --json-format, changes nothing
same_with_old() {
  run "$@"
  expected=$out$err$code
  for STUB_FAIL in path-info-old path-info-lix; do
    export STUB_FAIL
    run "$@"
    is "$*: the same with STUB_FAIL=$STUB_FAIL" "$out$err$code" "$expected"
  done
  unset STUB_FAIL
}

# same_rebuild_with_old: the same for the list of installed packages
same_rebuild_with_old() {
  rm "$installed"; run list
  expected=$out$err$(cat "$installed")
  for STUB_FAIL in path-info-old path-info-lix; do
    export STUB_FAIL
    rm "$installed"
    run list
    is "list, read again: the same with STUB_FAIL=$STUB_FAIL" "$out$err$(cat "$installed")" "$expected"
  done
  unset STUB_FAIL
}

section "path and has with nothing cached"
run path jq
is "path with nothing cached" "$out" "$NIX_STORE_DIR/${hash}10-jq-1.8.2-bin"
run has rg
is "has with nothing cached" "$out" "ripgrep${t}15.2.0${t}bin/rg${t}"
is "only list writes the installed list" "$(ls "$XDG_CACHE_HOME" 2>/dev/null)" ""

section "list when the configuration cannot be read"
export STUB_FAIL=manual
run_list jq
is "list: no marks" "$out" "jq${t}1.7${t}
jq${t}1.8.2${t}"
has_text "list: says that it cannot read" "$err" "cannot read /config: manual failed"
run_list --manual
has_text "list --manual says why" "$err" "/config could not be read"
is "list --manual still lists nix profile packages" "$out" "cowsay${t}3.8.4${t}manual
firefox${t}163.0${t}manual"
unset STUB_FAIL

section "list"
run_list
is "list: reads the configuration once" "$err" "Rebuilding the installed index."
installed=$cache/installed.tsv
source_of() { awk -F "$t" -v name="$1" '$1 == "package" && $7 == name { print $4 "/" $5 }' "$installed"; }
is "sources: nixpkgs" "$(source_of ripgrep)" "nixpkgs/pkgs"
is "sources: by pname if the version differs" "$(source_of curl)" "nixpkgs/pkgs"
is "sources: a flake input" "$(source_of gnome-calculator)" "tools/"
is "sources: a set, from Home Manager" "$(source_of htop)" "nixpkgs/kdePackages"
is "sources: unknown" "$(source_of procps)" "/"
run_list
is "list, piped" "$out" "busybox${t}1.36${t}auto
coreutils-full${t}9.12${t}auto
cowsay${t}3.8.4${t}manual
curl${t}8.17.0${t}manual
firefox${t}162.0.1${t}auto
firefox${t}163.0${t}manual
gnome-calculator${t}49.1${t}auto
htop${t}3.4.1${t}auto
jq${t}1.7${t}auto
jq${t}1.8.2${t}auto
nixos-enter${t}${t}auto
procps${t}4.0.7${t}auto
ripgrep${t}15.2.0${t}manual"
is "list exit code" "$code" 0
listed=$out
export STUB_LOG=$base/log
run_list
is "list again: the same, without Nix" "$out$err$(cat "$STUB_LOG" 2>/dev/null)" "$listed"
unset STUB_LOG
run_tty list 'c*'
is "list on a terminal" "$out" "coreutils-full   9.12         14.0 MiB          system
cowsay           3.8.4    *   16.0 MiB          system
curl             8.17.0   *   25.0 MiB   pkgs   system"
esc=$(printf '\033')
colour_tty() { unset NO_COLOR; run_tty "$@"; export NO_COLOR=1; }
colour_tty list 'c*'
is "list: versions are dim, and still aligned" "$out" "${esc}[1mcoreutils-full${esc}[0m   ${esc}[2m9.12${esc}[0m         14.0 MiB          system
${esc}[1mcowsay${esc}[0m           ${esc}[2m3.8.4${esc}[0m    *   16.0 MiB          system
${esc}[1mcurl${esc}[0m             ${esc}[2m8.17.0${esc}[0m   *   25.0 MiB   pkgs   system"
run list ripgrep
is "list: size, set and source" "$out" "ripgrep${t}15.2.0${t}manual${t}12582912${t}pkgs${t}system${t}"
run list jq
is "list: the size of all outputs" "$out" "jq${t}1.7${t}auto${t}23068672${t}${t}system${t}
jq${t}1.8.2${t}auto${t}22020096${t}${t}system${t}"
run list --size '*o*p*'
is "list --size" "$(printf '%s' "$out" | cut -f 1)" "$(printf '%s\n' procps htop)"
run list --source --size
is "list --source --size" "$(printf '%s' "$out" | cut -f 1,2,6 | head -5)" "htop${t}3.4.1${t}home-manager
firefox${t}163.0${t}profile
ripgrep${t}15.2.0${t}system
firefox${t}162.0.1${t}system
coreutils-full${t}9.12${t}system"
is "list --source: a flake input" "$(printf '%s' "$out" | tail -1 | cut -f 1,6)" "gnome-calculator${t}tools"
run_tty list --set '*c*u*'
is "list --set on a terminal" "$out" "pkgs: 1 package, 25.0 MiB
curl               8.17.0   *   25.0 MiB   pkgs   system

unknown set: 2 packages, 32.0 MiB
coreutils-full     9.12         14.0 MiB          system
gnome-calculator   49.1         18.0 MiB          tools"
run_tty list --set --source htop
is "list --set --source on a terminal" "$out" "home-manager, kdePackages: 1 package, 21.0 MiB
htop   3.4.1   21.0 MiB   kdePackages   home-manager"
run list --deps --size openssl
is "list --deps: sizes are added up" "$out" "openssl${t}3.5.1${t}dep${t}47185920${t}${t}${t}
openssl${t}3.0.18${t}dep${t}55574528${t}${t}${t}"
run list busybox
is "list: a completely hidden package" "$out" "busybox${t}1.36${t}auto${t}84934656${t}pkgs${t}system${t}hidden"
run_tty list busybox
is "list: hidden, on a terminal" "$out" "busybox   1.36   81.0 MiB   pkgs   system   hidden"
run has ls
is "has: a completely hidden package" "$out" "coreutils-full${t}9.12${t}bin/ls${t}
busybox${t}1.36${t}bin/ls${t}hidden"
run path busybox
is "path: a completely hidden package" "$out" "$NIX_STORE_DIR/${hash}40-busybox-1.36-bin"
run deps-on busybox
has_text "deps-on: a completely hidden package" "$err" "no installed package needs busybox"
run_list --manual
is "list --manual" "$out" "cowsay${t}3.8.4${t}manual
curl${t}8.17.0${t}manual
firefox${t}163.0${t}manual
ripgrep${t}15.2.0${t}manual"
is "list --manual has nothing to explain" "$err" ""
run_list RIP
is "list ignores case" "$out" "ripgrep${t}15.2.0${t}manual"
run_list --deps openssl
is "list --deps" "$out" "openssl${t}3.0.18${t}dep
openssl${t}3.5.1${t}dep"
run_tty list --deps openssl
is "list --deps on a terminal" "$out" "openssl   3.0.18   ~   53.0 MiB
openssl   3.5.1    ~   45.0 MiB"
run_list openssl
is "list without --deps" "$out$code" 1
run list a b
is "list with two patterns" "$code" 2
run list --nonsense
is "list with an unknown option" "$code" 2

# Only a profile of the user's own changes, as after nix-env or nix profile
export STUB_LOG=$base/log
: > "$STUB_LOG"
export NIXQUERY_PROFILES="$base/profiles/system::$base/profiles/user::$base/profiles/default"
run_list
is "nix-env: the list is updated" "$err" "Rebuilding the installed index."
is "nix-env: the configuration is not read" "$(grep -c manual.nix "$STUB_LOG")" 0
unset STUB_LOG
is "nix-env: with the same sources" "$(source_of curl) $(source_of htop)" "nixpkgs/pkgs nixpkgs/kdePackages"
is "nix-env: with the same marks" "$out" "$(printf '%s\n' "$listed" "foo${t}1.0${t}auto" | LC_ALL=C sort)"
# Another system profile, as after a rebuild
export NIXQUERY_PROFILES="$base/profiles/system"
run_list cowsay
is "a rebuild: the list is updated" "$out$err" "cowsay${t}3.8.4${t}autoRebuilding the installed index."
export NIXQUERY_PROFILES="$base/profiles/system::$base/profiles/user::$base/profiles/default" STUB_FAIL=manual
run_list ripgrep
is "a rebuild: old marks are used if new ones cannot be read" "$out" "ripgrep${t}15.2.0${t}manual"
unset STUB_FAIL
NIXQUERY_PROFILES=$system_and_user
run_list

export STUB_LOG=$base/log
: > "$STUB_LOG"
rm "$installed"
run_list
has_text "list: tells Nix what is in the profiles" "$(cat "$STUB_LOG")" "
ripgrep-15.2.0
"
is "list: asks about the store once, although it reads the profiles twice" "$(grep 'path-info' "$STUB_LOG" | grep -c system-path)" 1
is "list: asks once more, about hidden packages" "$(grep 'path-info' "$STUB_LOG" | grep -c busybox)" 1
is "list: that is all" "$(grep -cE '^nix(-store)? ' "$STUB_LOG")" 2
: > "$STUB_LOG"
run list --deps openssl
is "list --deps: asks about the store once" "$(grep -cE '^nix(-store)? ' "$STUB_LOG")" 1
rm "$installed"; : > "$STUB_LOG"
unset STUB_LOG
run_list
is "list: hidden packages are found again" "$out" "$listed"
same_rebuild_with_old
same_with_old list --deps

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
is "path: the attribute, manually installed" "$out" "$NIX_STORE_DIR/${hash}20-firefox-163.0"
has_text "path: names the other" "$err" "${hash}13-firefox-162.0.1"
is "path: exit code" "$code" 0
run path gnome-calculator
is "path by pname" "$out" "$NIX_STORE_DIR/${hash}18-gnome-calculator-49.1"
run path rg-alias
is "path: the name in the store differs from the attribute" "$out$err" "$NIX_STORE_DIR/${hash}12-ripgrep-15.2.0"
run path openssl_4
is "path: Nix knows it, but it is not installed" "$out$err$code" 'n$: "openssl_4" is not installed1'
run path Ripgrep
is "path is exact" "$out$code" 1
run path
is "path without a package" "$code" 2

section "the first search"
run search cowsay
is "the first search downloads the list" "$out" "cowsay${t}3.8.4${t}installed${t}Program which generates c ASCII pictures of a cow with a message"
is "the first search says so" "$err" "Rebuilding the search index: reading the packages of /config's flake inputs.
Rebuilding the search index: downloading the package list of nixpkgs 1fbe61b."
run_list
is "the installed list does not depend on the package list" "$out" "$listed"

section "files from another nixquery"
sed '1s/^nixquery [^ ]* [^'"$t"']*/nixquery 0.1.0 another/' "$installed" > "$base/other" && cp "$base/other" "$installed"
cp "$base/other" "$cache/packages.tsv"
run path jq
is "another commit: works without the files" "$out" "$NIX_STORE_DIR/${hash}10-jq-1.8.2-bin"
is "another commit: the files are deleted" "$(ls "$cache")" "inputs.tsv"
run_list
is "another commit: the installed list is made again" "$out$err" "${listed}Rebuilding the installed index."
run search cowsay
has_text "another commit: the package list is downloaded again" "$err" "downloading the package list"

section "progress bars"
rm -r "$cache"
run_tty search cowsay
has_text "progress: search index" "$err" "[##############################] 100% search index"
has_text "progress: flake inputs" "$err" "100% flake inputs"
has_text "progress: erased" "$err" "100% flake inputs$(printf '\r\033[K')"
run_tty list cowsay
has_text "progress: installed index" "$err" "| Reading the configuration… 0 s"
is "progress: no bar for the installed index" "$(printf '%s' "$err" | grep -c '%')" 0
has_text "progress: spinner erased" "$err" " s$(printf '\r\033[K')"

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
run has desktop
is "has: every desktop entry ends with .desktop" "$out$code" 1
run has .desktop
is "has: only the ending" "$out$code" 1
run has Calculator.desktop
has_text "has: part of a desktop entry, with the ending" "$out" "org.gnome.Calculator.desktop"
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
run search procps --limit 1
is "search: the attribute before others with that pname" "$out" "procps${t}4.0.7${t}installed${t}Utilities that give information about processes"
run search benchstta
is "search: a typo in a package of a set" "$out$err$code" "emacsPackages.benchstat${t}1.0${t}${t}Compare benchmarksNo match for \"benchstta\". Similar names:0"
run search gizmo --limit 1
is "search: a name that starts with the word, before others with that pname" "$out" "gizmo_4${t}4.1${t}${t}A gadget"
run search http_parser.rb
is "search: a name with a dot" "$out" "rubyPackages.http_parser.rb${t}0.8${t}${t}Parser"
run search rubyPackages.http_parser.rb
is "search: a name with a dot, in its set" "$out$err" "rubyPackages.http_parser.rb${t}0.8${t}${t}Parser"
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
tools#calc${t}49.1${t}installed${t}Calculator c from another  flake"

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
# A profile with one of the merged packages
requests=${hash}60-python3.14-requests-2.32.5
mkdir -p "$NIX_STORE_DIR/$requests" "$NIX_STORE_DIR/${hash}07-profile"
: > "$NIX_STORE_DIR/.refs/$requests"
echo "$requests" > "$NIX_STORE_DIR/.refs/${hash}07-profile"
ln -s "$NIX_STORE_DIR/${hash}07-profile" "$base/profiles/python"
NIXQUERY_PROFILES="$base/profiles/system::$base/profiles/python"
run search requests
is "search: of duplicates, the installed one is shown" "$(printf '%s' "$out" | tail -1)" "python314Packages.requests${t}2.32.5${t}installed${t}HTTP library for Python"
NIXQUERY_PROFILES=$system_and_user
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
run search 'rip*ep'
is "search: *" "$(printf '%s' "$out" | cut -f1)" "ripgrep"
run search 'ripgre?'
is "search: ?" "$(printf '%s' "$out" | cut -f1)" "ripgrep"
run search 'emacs*.bench*'
is "search: * in a set" "$(printf '%s' "$out" | cut -f1)" "emacsPackages.benchstat"
run search 'qqq*'
is "search: * without a match" "$out$code$err" '1n$: no package matches "qqq*"'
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
is "a new revision: says so" "$err" "Rebuilding the search index: downloading the package list of nixpkgs 2222222."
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
has_text "no published list: says so" "$err" "Rebuilding the search index: reading the packages of nixpkgs."
run search python3Packages.
is "read from Nix: the extra sets" "$out" "python3Packages.requests${t}2.32.5${t}${t}HTTP library for Python"
is "read from Nix for this revision: no reminder" "$err" ""
echo 26.11.20261220.1fbe61b > "$NIXQUERY_VERSION_FILE"
run search --update
is "--update alone" "$out$code" 0
has_text "--update alone: counts" "$err" "The package list has 53 packages."

section "a custom nixpkgs"
printf 'flake=/config\nnixpkgs=/my/nixpkgs\n' > "$settings"
run search cowsay
is "custom: not updated by itself" "$out" "$result"
has_text "custom: another nixpkgs" "$err" "the package list is not from the current nixpkgs"
run search --update cowsay
is "custom: --update" "$out" "$result"
has_text "custom: --update reads it" "$err" "Rebuilding the search index: reading the packages of /my/nixpkgs."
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
run_list cowsay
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
is "inputs: read again when flake.lock changes" "$err" "Rebuilding the search index: reading the packages of $HOME/flake's flake inputs."
echo "flake=/config" > "$settings"
run search cowsay
run_list

section "info"
export STUB_LOG=$base/log
: > "$STUB_LOG"
run info ripgrep
is "info: no store path is worked out" "$(grep -c -- '--argstr paths' "$STUB_LOG")" 0
is "info: asks about the store once" "$(grep -cE '^nix(-store)? ' "$STUB_LOG")" 1
has_text "info: names the JSON format" "$(cat "$STUB_LOG")" "path-info --json --recursive --json-format 2 $NIX_STORE_DIR/"
: > "$STUB_LOG"
run info rg-alias
has_text "info: installed under another attribute" "$out" "installed${t}yes, manual"
is "info: then the store path is needed" "$(grep -c -- '--argstr paths' "$STUB_LOG")" 1
unset STUB_LOG
run info ripgrep
is "info" "$out" "name${t}ripgrep
version${t}15.2.0
description${t}Utility that searches
homepage${t}https://example.org/ripgrep
licence${t}Unlicense OR MIT
command${t}rg
from${t}nixpkgs
installed${t}yes, manual
binaries${t}rg
path${t}$NIX_STORE_DIR/${hash}12-ripgrep-15.2.0
size${t}12582912
with dependencies${t}30408704
depends on${t}openssl 3.5.1
build dependencies${t}cargo 1.99.1
build dependencies${t}rustc-wrapper 1.99.1"
run info curl
has_text "info: outputs" "$out" "depends on${t}openssl 3.0.18 (bin)
depends on${t}openssl 3.5.1 (bin, out)"
export COLUMNS=100
run_tty info curl
plain=$out
has_text "info: dependencies on a terminal" "$plain" "openssl 3.0.18 (bin), openssl"
colour_tty info curl
export COLUMNS=60
has_text "info: versions are dim" "$out" "openssl ${esc}[2m3.0.18 (bin)${esc}[0m, openssl"
is "info: colour changes nothing else" "$(printf '%s' "$out" | sed "s/$esc\[[0-9]*m//g")" "$plain"
run info firefox
is "info: another version is installed" "$out" "name${t}firefox
version${t}164.0
description${t}Web browser
from${t}nixpkgs
installed${t}yes, manual
installed version${t}163.0
hidden binaries${t}firefox
version in use${t}162.0.1
path${t}$NIX_STORE_DIR/${hash}20-firefox-163.0
size${t}20971520
with dependencies${t}20971520"
run info 'tools#calc'
has_text "info: desktop entries" "$out" "
desktop entries${t}org.gnome.Calculator.desktop
"
run info openssl
is "info: only a dependency" "$out" "name${t}openssl
version${t}3.5.1
from${t}nixpkgs
installed${t}no, non-profile dependency
non-profile versions${t}3.0.18
non-profile versions${t}3.5.1
dependents${t}curl 8.17.0
dependents${t}ripgrep 15.2.0"
run info openssl_4
is "info: only other versions are there" "$out" "name${t}openssl_4
version${t}4.0
from${t}nixpkgs
installed${t}no
non-profile versions${t}3.0.18
non-profile versions${t}3.5.1"
run info 'zen-browser#twilight'
is "info: a flake input" "$out" "name${t}zen-browser#twilight
version${t}1.28t
description${t}Private web browser
from${t}flake input zen-browser
installed${t}no"
run_tty info hello
is "info on a terminal" "$out" "name                 hello
version              2.12
description          Friendly [31m greeting
from                 nixpkgs
installed            no
build dependencies   tool01 1, tool02 1, tool03 1,
                     tool04 1, tool05 1, tool06 1,
                     tool07 1, tool08 1, tool09 1,
                     tool10 1, tool11 1, tool12 1,
                     tool13 1, tool14 1, tool15 1,
                     tool16 1, tool17 1, tool18 1,
                     tool19 1, tool20 1, tool21 1,
                     tool22 1"
run info ripgrpe
is "info: unknown" "$out$code" 1
is "info: suggests" "$err" 'n$: no package "ripgrpe"; similar names: ripgrep'
run info rip
is "info: only similar names are suggested" "$err" 'n$: no package "rip"'
run info benchstat
is "info: suggests the same name in a set" "$err" 'n$: no package "benchstat"; similar names: emacsPackages.benchstat'
run info coreutils-full
is "info: the store has a longer version than Nix" "$(printf '%s' "$out" | grep version)" "version${t}9"
run info gnome-calculator
has_text "info: an installed package by the name that list shows" "$out" "name${t}tools#calc"
has_text "info: by the name that list shows, installed" "$out" "installed${t}yes, automatic"
run info nixos-enter
is "info: installed, but unknown to Nix" "$out$err$code" "name${t}nixos-enter
installed${t}yes, automatic
binaries${t}nixos-enter
path${t}$NIX_STORE_DIR/${hash}19-nixos-enter
size${t}19922944
with dependencies${t}199229440"
run info jq
has_text "info: another version that is not hidden" "$out" "
other version${t}1.7
"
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
is "deps: itself is left out" "$out" "openssl${t}3.5.1${t}${t}"
is "deps: installed, so no download" "$(grep -c -- '--store' "$STUB_LOG")" 0
rm "$STUB_LOG"
export STUB_LOG=$base/log
: > "$STUB_LOG"
run deps rg-alias
is "deps: installed under another name" "$out$(grep -c -- '--store' "$STUB_LOG")" "openssl${t}3.5.1${t}${t}0"
rm "$STUB_LOG"
run deps hello
is "deps: not installed" "$out" "glibc${t}2.42${t}${t}"
is "deps: not installed, so its store path is needed" "$(grep -c -- '--argstr paths' "$STUB_LOG")" 1
is "deps: asks the cache" "$(grep -c -- '--store https://cache.nixos.org' "$STUB_LOG")" 1
unset STUB_LOG
run deps curl
is "deps: outputs, piped" "$out" "openssl${t}3.0.18${t}${t}bin
openssl${t}3.5.1${t}${t}bin,out"
run_tty deps curl
is "deps: outputs, on a terminal" "$out" "openssl   3.0.18 (bin)
openssl   3.5.1 (bin, out)"
run deps cowsay
is "deps: none" "$out$code" 1
is "deps: none, message" "$err" 'n$: cowsay needs no other packages'
run deps ripgrpe
is "deps: unknown" "$err$code" 'n$: no package "ripgrpe"; similar names: ripgrep1'
run deps 'zen-browser#twilight'
is "deps: not in the cache" "$out$code" 2
is "deps: not in the cache, message" "$err" 'n$: cache.nixos.org does not have zen-browser#twilight, so what it needs is not known'

section "deps-on"
run deps-on openssl
is "deps-on a dependency" "$out" "curl${t}8.17.0${t}profile${t}
ripgrep${t}15.2.0${t}profile${t}"
run_tty deps-on openssl
is "deps-on: on a terminal" "$out" "curl      8.17.0   [in profile]
ripgrep   15.2.0   [in profile]"
run deps-on openssl_4
is "deps-on: the name in the store differs from the attribute" "$out" "curl${t}8.17.0${t}profile${t}
ripgrep${t}15.2.0${t}profile${t}"
run deps-on curl
is "deps-on: nothing" "$out$code" 1
is "deps-on: nothing, message" "$err" 'n$: no installed package needs curl'
run deps-on nosuch
is "deps-on: unknown" "$out$code" 1
is "deps-on: unknown, message" "$err" 'n$: nothing installed contains "nosuch"'

section "an older Nix without path-info --json-format"
export STUB_LOG=$base/log STUB_FAIL=path-info-old
: > "$STUB_LOG"
run info ripgrep
is "older Nix: asks again without the option" "$(grep -c "path-info --json --recursive $NIX_STORE_DIR/" "$STUB_LOG")" 1
unset STUB_LOG STUB_FAIL
for name in curl firefox openssl hello busybox nosuch; do same_with_old info "$name"; done
same_with_old deps-on openssl

section "path-info gives no usable answer"
for failure in path-info path-info-format path-info-partial; do
  message='nix path-info gave no usable answer'
  [ $failure = path-info ] && message='path-info failed'
  export STUB_FAIL=$failure
  run info curl
  is "$failure: info, code" "$code" 2
  is "$failure: info says why, once" "$err" "n\$: $message"
  has_text "$failure: info still has the description" "$out" "name${t}curl"
  run deps-on openssl
  is "$failure: deps-on" "$out$err$code" "n\$: ${message}2"
  run list --deps
  is "$failure: list --deps" "$err$code" "n\$: ${message}2"
  mv "$installed" "$installed.kept"
  run list
  is "$failure: list, read again" "$out$code" 2
  has_text "$failure: list says why" "$err" "$message"
  is "$failure: nothing is written down" "$([ -e "$installed" ] && echo written)" ""
  mv "$installed.kept" "$installed"
  unset STUB_FAIL
done

section "outputs with unusual names"
rm "$cache/installed.tsv"
NIXQUERY_PROFILES="::$base/profiles/outputs"
run list
is "outputs: list" "$(printf '%s' "$out" | cut -f 1,2,4)" "bind${t}9.20${t}147849216
bind${t}9.20-wrapped${t}77594624
help${t}${t}160432128
scripts${t}${t}152043520"
same_rebuild_with_old
same_with_old list --deps bind
run path bind
is "outputs: path, the one with bin" "$out" "$NIX_STORE_DIR/${hash}70-bind-9.20-host"
run path bind --output host
is "outputs: path --output" "$out" "$NIX_STORE_DIR/${hash}70-bind-9.20-host"
run path scripts --output extra
is "outputs: path --output, without a version" "$out" "$NIX_STORE_DIR/${hash}72-scripts-extra"
run path scripts
has_text "outputs: path, without a version" "$out" "-scripts"
run deps bind
is "outputs: they are not dependencies" "$out$code" 1
run deps-on bind
is "outputs: deps-on" "$out" "bind${t}9.20-wrapped${t}profile${t}"
same_with_old deps-on bind
same_with_old info bind
run list --deps bind
is "outputs: list --deps" "$(printf '%s' "$out" | cut -f 1-3)" "bind${t}9.20${t}manual
bind${t}9.20-wrapped${t}manual"
run deps help
is "outputs: another path of the same name" "$out" "help${t}${t}${t}"
rm "$cache/installed.tsv"
NIXQUERY_PROFILES=$system_and_user
run_list > /dev/null

section "wrappers"
rm "$cache/installed.tsv"
NIXQUERY_PROFILES="::$base/profiles/wrappers"
run list
is "wrappers: the size includes the unwrapped package" "$(printf '%s' "$out" | cut -f 1,2,4)" "browser${t}2.0${t}112197632
cc-wrapper${t}3.0${t}116391936
office${t}1.0-wrapped${t}160432128
other${t}1.0${t}59768832"
same_rebuild_with_old
rm "$cache/installed.tsv"
NIXQUERY_PROFILES=$system_and_user
run_list > /dev/null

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

section "help and errors"
run --help
is "--help" "$code$err" 0
for word in list search info has deps deps-on path config --update; do has_text "--help: $word" "$out" "$word"; done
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
run install --help
is "an unknown command with --help" "$out$code" 2
run path ''
is "path: empty name" "$out$code" 2
for arguments in '-ab' 'jq -ab' '--manual -ab'; do
  # shellcheck disable=SC2086
  run list $arguments
  is "list $arguments" "$err$code" 'n$: unknown option -ab; see: n$ --help2'
done
if [ -c /dev/full ]; then
  for arguments in list 'path jq' --help; do
    # shellcheck disable=SC2086
    $check "$n" $arguments > /dev/full 2> "$base/err"
    is "output that cannot be written: $arguments" "$?" 2
  done
fi
run --nonsense
is "an unknown option" "$out$code" 2

old_path=$PATH
mkdir "$base/tools"
for tool in cat rm; do ln -s "$(command -v $tool)" "$base/tools/$tool"; done
PATH=$base/tools
for command in 'info ripgrep' 'deps hello' 'deps-on jq' 'config --flake /x'; do
  # shellcheck disable=SC2086
  run $command
  is "without Nix: $command" "$out$code" 2
  has_text "without Nix, message: $command" "$err" 'Nix was not found; is it installed and on your PATH?'
done
run search cowsay
is "search needs no Nix" "$out$err$code" "${result}0"
run_list
is "list needs no Nix" "$out$err$code" "${listed}0"
run has rg
is "has needs no Nix" "$code" 0
rm "$cache/installed.tsv"
run_list
is "list without Nix or an installed list" "$out$code" 2
PATH=$old_path

section "end"
exit 0
