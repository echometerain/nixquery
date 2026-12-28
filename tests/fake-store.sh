#!/bin/sh
# fake-store.sh FOLDER: builds a small Nix store and its profiles in FOLDER.
# Each path's references are listed in store/.refs/<name>, read by stub/nix-store.
set -eu
base=$1
store=$base/store
mkdir -p "$store/.refs" "$store/.refs-remote" "$store/.derivers"

name() { printf '%032d-%s' "$1" "$2"; } # the number stands in for the hash
path() { printf '%s/%s' "$store" "$(name "$1" "$2")"; }

# package NUMBER NAME [FILE...]
package() {
  folder=$(path "$1" "$2"); refs=$store/.refs/$(name "$1" "$2"); shift 2
  mkdir -p "$folder"; : > "$refs"
  for file; do mkdir -p "$folder/$(dirname "$file")"; echo program > "$folder/$file"; done
}
# refs NUMBER NAME [NUMBER NAME]...: the first one refers to the others
refs() {
  file=$store/.refs/$(name "$1" "$2"); shift 2
  while [ $# -gt 0 ]; do name "$1" "$2"; echo; shift 2; done >> "$file"
}
# link NUMBER NAME FILE NUMBER NAME: the first one's FILE is a link to the second one's
link() {
  folder=$(path "$1" "$2")
  mkdir -p "$folder/$(dirname "$3")"
  ln -s "$(path "$4" "$5")/$3" "$folder/$3"
}

# deriver NAME NUMBER NAME...: these come from the derivation NAME
deriver() {
  drv=$1; shift
  while [ $# -gt 0 ]; do echo "$(path 99 "$drv.drv")" > "$store/.derivers/$(name "$1" "$2")"; shift 2; done
}

desktop=share/applications
package 10 jq-1.8.2-bin bin/jq
package 11 jq-1.8.2-man share/man/man1/jq.1
package 12 ripgrep-15.2.0 bin/rg bin/.rg-wrapped
package 13 firefox-162.0.1 bin/firefox $desktop/firefox.desktop
package 14 coreutils-full-9.12 bin/uptime bin/ls
package 15 procps-4.0.7 bin/uptime
package 16 cowsay-3.8.4 bin/cowsay
package 17 openssl-3.5.1 bin/openssl
package 18 gnome-calculator-49.1 $desktop/org.gnome.Calculator.desktop
package 19 nixos-enter bin/nixos-enter
package 20 firefox-163.0 bin/firefox
package 21 htop-3.4.1 bin/htop
package 22 jq-1.7
package 23 foo-1.0
package 24 foo-1.0
package 25 curl-8.17.0 bin/curl
refs 12 ripgrep-15.2.0 12 ripgrep-15.2.0 17 openssl-3.5.1
refs 25 curl-8.17.0 17 openssl-3.5.1 28 openssl-3.5.1-bin 27 openssl-3.0.18-bin
# Two versions of a dependency, each with an output that needs the other output
package 26 openssl-3.0.18
package 27 openssl-3.0.18-bin
package 28 openssl-3.5.1-bin
refs 27 openssl-3.0.18-bin 26 openssl-3.0.18
refs 28 openssl-3.5.1-bin 17 openssl-3.5.1

# In the configuration but not in a profile: hidden, not linked, and hidden with another version in use
package 40 busybox-1.36-bin bin/ls
package 41 busybox-1.36-man share/man/man1/ls.1
package 42 unlinked-1.0 bin/unlinked bin/ls
package 43 no-commands-1.0 etc/no-commands
package 44 firefox-150.0 bin/firefox

# The system profile
package 1 system-path
refs 1 system-path 10 jq-1.8.2-bin 11 jq-1.8.2-man 12 ripgrep-15.2.0 13 firefox-162.0.1 \
  14 coreutils-full-9.12 15 procps-4.0.7 16 cowsay-3.8.4 18 gnome-calculator-49.1 19 nixos-enter 22 jq-1.7 25 curl-8.17.0
link 1 system-path bin/jq 10 jq-1.8.2-bin
link 1 system-path bin/rg 12 ripgrep-15.2.0
link 1 system-path bin/firefox 13 firefox-162.0.1
link 1 system-path $desktop/firefox.desktop 13 firefox-162.0.1
link 1 system-path bin/uptime 14 coreutils-full-9.12
link 1 system-path bin/ls 14 coreutils-full-9.12
link 1 system-path bin/cowsay 16 cowsay-3.8.4
link 1 system-path $desktop/org.gnome.Calculator.desktop 18 gnome-calculator-49.1
link 1 system-path bin/curl 25 curl-8.17.0

# A user profile that contains Home Manager's packages. Its bin is one link.
package 3 home-manager-path
refs 3 home-manager-path 21 htop-3.4.1
link 3 home-manager-path bin/htop 21 htop-3.4.1
package 4 env-manifest.nix
package 2 user-environment
refs 2 user-environment 2 user-environment 3 home-manager-path 4 env-manifest.nix 16 cowsay-3.8.4 20 firefox-163.0
link 2 user-environment bin 3 home-manager-path

# A profile with two builds of one package, listed out of order
package 5 user-environment
refs 5 user-environment 24 foo-1.0 23 foo-1.0

# A profile with outputs that have unusual names, or no version; and a package that only looks like one
package 70 bind-9.20-host bin/host
package 71 bind-9.20-man share/man/man1/host.1
package 72 scripts-extra bin/extra
package 73 scripts bin/scripts
package 74 bind-9.20-wrapped bin/wrapped
package 75 bind-9.20-dnsutils bin/dig
package 76 help share/help
package 77 help bin/help
deriver bind-9.20 70 bind-9.20-host 71 bind-9.20-man 75 bind-9.20-dnsutils
deriver scripts 72 scripts-extra 73 scripts
deriver bind-9.20-wrapped 74 bind-9.20-wrapped
refs 74 bind-9.20-wrapped 70 bind-9.20-host 75 bind-9.20-dnsutils
refs 77 help 77 help 76 help
package 8 user-environment
refs 8 user-environment 70 bind-9.20-host 71 bind-9.20-man 72 scripts-extra 73 scripts 74 bind-9.20-wrapped 77 help

# A profile with wrappers, named in each of the usual ways, and a package that needs another build of cc
package 50 office-1.0-wrapped bin/office
package 51 office-1.0 bin/office
package 52 office-1.0-lib lib/office
package 53 browser-2.0 bin/browser
package 54 browser-unwrapped-2.0 bin/browser
package 55 cc-wrapper-3.0 bin/cc
package 56 cc-3.0 bin/cc
package 57 other-1.0 bin/other
package 58 cc-3.0 bin/cc
package 59 other-1.0-lib lib/other
refs 50 office-1.0-wrapped 50 office-1.0-wrapped 51 office-1.0 52 office-1.0-lib 17 openssl-3.5.1
refs 53 browser-2.0 54 browser-unwrapped-2.0
refs 55 cc-wrapper-3.0 56 cc-3.0
refs 57 other-1.0 58 cc-3.0 59 other-1.0-lib
package 9 user-environment
refs 9 user-environment 50 office-1.0-wrapped 53 browser-2.0 55 cc-wrapper-3.0 57 other-1.0

mkdir -p "$base/profiles"
ln -s "$(path 9 user-environment)" "$base/profiles/wrappers"
ln -s "$(path 8 user-environment)" "$base/profiles/outputs"
ln -s "$(path 1 system-path)" "$base/profiles/system"
ln -s "$(path 2 user-environment)" "$base/profiles/user"
ln -s "$base/profiles/user" "$base/profiles/user-again"
ln -s "$(path 5 user-environment)" "$base/profiles/default"

# What the binary cache knows
echo "$(name 30 glibc-2.42)" > "$store/.refs-remote/$(name 31 hello-2.12)"
echo "$(name 31 hello-2.12)" >> "$store/.refs-remote/$(name 31 hello-2.12)"
