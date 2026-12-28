#!/bin/sh
# real.sh N: runs n$ (N) and its Nix expressions with the real Nix, which commands.sh replaces by
# stubs, on the configuration in tests/system. Needs the network. Leaves the user's files alone.
set -u
n=$1
tests=$(cd "$(dirname "$0")" && pwd -P)
base=$(mktemp -d) && base=$(cd "$base" && pwd -P) || exit 1
trap 'rm -rf "$base"' EXIT
export XDG_CACHE_HOME="$base/cache" XDG_CONFIG_HOME="$base/config" NIXQUERY_VERSION_FILE="$base/version"
unset NIXQUERY_TTY NIXQUERY_RELEASES
flake=$tests/system
t=$(printf '\t')

fail() { # WHAT, then the output on stdin
  echo "FAILED: $1" | tee -a "$base/failures" # a file, as this may run in a subshell
  sed 's/^/    /' | head -40
}
has_row() { # WHAT ROW: the output has a line that matches this basic regular expression
  grep -q "^$2\$" "$base/out" || { echo "no line like: $2"; cat "$base/err" "$base/out"; } | fail "$1"
}
has_no_row() { # WHAT ROW
  grep "^$2\$" "$base/out" > "$base/found" && fail "$1" < "$base/found"
}
run() { # ARGUMENT...: runs n$, which must find something and not warn
  echo "n\$ $*"
  "$n" "$@" > "$base/out" 2> "$base/err" || fail "n\$ $*: exit code" < "$base/err"
  grep -q -e '^n\$:' -e '^warning:' "$base/err" && fail "n\$ $*: messages" < "$base/err"
}
evaluate() { # FILE NAME VALUE...: evaluates one of our expressions, as n$ does
  file=$1; shift
  echo "$file $*"
  for word; do set -- "$@" "$word"; shift; done
  arguments=
  while [ $# -gt 0 ]; do arguments="$arguments --argstr $1 $2"; shift 2; done
  # No value has a space in it.
  # shellcheck disable=SC2086
  nix-instantiate --option extra-experimental-features 'nix-command flakes' --eval --raw \
    "$tests/../nix/$file" $arguments > "$base/out" 2> "$base/err" || fail "$file: exit code" < "$base/err"
}
of_nixpkgs() { # ATTRIBUTE of the nixpkgs that tests/system uses
  nix --extra-experimental-features 'nix-command flakes' eval --raw --impure \
    --expr "(builtins.getFlake \"$flake\").inputs.nixpkgs.$1"
}

nix --version
version=$(of_nixpkgs lib.version) && revision=$(of_nixpkgs rev) || exit 1
echo "nixpkgs $version"
echo "$version" > "$NIXQUERY_VERSION_FILE"

# manual.nix: NixOS with Home Manager in it
evaluate manual.nix flake "$flake" host machine user alice
for name in hello kcalc jq ripgrep; do has_row "$name is manual" "manual$t$name-[0-9.]*$t$name"; done
for name in git bat; do
  has_row "$name is known" "from$t$name-[0-9.]*$t$name$t.*"
  has_no_row "$name is automatic" "manual$t$name-.*"
done
has_row "hello is at the top level" "from${t}hello-[0-9.]*${t}hello${t}nixpkgs${t}pkgs"
has_row "kcalc is in a set" "from${t}kcalc-[0-9.]*${t}kcalc${t}nixpkgs${t}kdePackages"
has_row "home-manager is from an input" "from${t}home-manager[^$t]*${t}home-manager${t}home-manager${t}"
has_row "the system's packages are known" "known${t}system"
has_row "Home Manager's packages are known" "known${t}home"
has_row "store paths" "unused${t}system$t/nix/store/.*-hello-[0-9.]*"

# manual.nix: Home Manager by itself
evaluate manual.nix flake "$flake" host none user bob
has_row "fd is manual" "manual${t}fd-[0-9.]*${t}fd"
has_no_row "bat is automatic" "manual${t}bat-.*"
has_row "Home Manager's packages are known" "known${t}home"
has_no_row "there is no system" "known${t}system"

# The published list, and inputs.nix
run config --flake "$flake"
run search ripgrep
has_row "search: from the published list" "ripgrep${t}[0-9.]*$t.*"
run search home-manager#
has_row "search: from an input" "home-manager#home-manager$t.*"

# set.nix, for the sets that "nix search" leaves out
nixpkgs=github:NixOS/nixpkgs/$revision
for set in emacsPackages rPackages python3Packages luaPackages coqPackages beamPackages; do
  evaluate set.nix nixpkgs "$nixpkgs" set "$set"
  has_row "$set has packages" "$set\.[^$t]*${t}[^$t]*${t}[^$t]*$t.*"
done

# "nixpkgs" must be the one in the registry, which NixOS sets to its own. Nix 2.26 uses unstable instead.
nix --extra-experimental-features 'nix-command flakes' registry add nixpkgs "$nixpkgs"
nix-instantiate --option extra-experimental-features 'nix-command flakes' --eval --raw \
  --expr '(builtins.getFlake "nixpkgs").rev' > "$base/out" 2> "$base/err"
has_row "nixpkgs is the one in the registry" "$revision"

# info.nix
run config --nixpkgs "$nixpkgs"
run info hello
has_row "info: version" "version${t}[0-9.]*"
has_row "info: licence" "licence${t}GPL-3.0-or-later"
has_row "info: command" "command${t}hello"
run info python3Packages.requests
has_row "info: build dependencies" "build dependencies$t.*"
run info home-manager#home-manager
has_row "info: from an input" "from${t}flake input home-manager"
evaluate info.nix nixpkgs "$nixpkgs" flake "$flake" attr openssl paths yes
has_row "info: store paths" "path$t/nix/store/.*-openssl-[0-9.]*-dev"
has_row "info: installed outputs" "install$t/nix/store/.*-openssl-[0-9.]*-bin"

# Nix's own output
run search --update hello
has_row "search: read from Nix" "hello${t}[0-9.]*$t.*"

[ ! -e "$base/failures" ] || exit 1
echo "all as expected"
