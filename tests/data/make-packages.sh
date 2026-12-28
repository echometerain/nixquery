#!/bin/sh
# make-packages.sh search|published: prints what "nix search nixpkgs ^ --json" would, or
# the package list that NixOS publishes.
format=$1
package() { # ATTRIBUTE PNAME VERSION DESCRIPTION
  if [ "$format" = search ]; then
    printf '%s"legacyPackages.x86_64-linux.%s":{"description":"%s","pname":"%s","version":"%s"}' "$comma" "$1" "$4" "$2" "$3"
  else
    printf '%s"%s":{"meta":{"available":true,"description":"%s"},"name":"%s-%s","pname":"%s","version":"%s"}' \
      "$comma" "$1" "$4" "$2" "$3" "$2" "$3"
  fi
  comma=,
}
comma=
if [ "$format" = search ]; then printf '{'; else printf '{"packages":{'; fi
package ripgrep ripgrep 15.2.0 'Utility that combines the usability of The Silver Searcher with\tthe raw\nspeed of grep'
package repgrep repgrep 0.17.1 'Interactive replacer for ripgrep that makes it easy to find and replace across files'
package firefox firefox 162.0.1 'Web browser built from Firefox source tree'
package firefox-beta firefox-beta 163.0 'Web browser built from Firefox Beta source tree'
package jq jq 1.8.2 'Lightweight and flexible command-line JSON processor'
package cowsay cowsay 3.8.4 'Program which generates\u001bc ASCII pictures of a cow with a message'
package htop htop 3.4.1 'Interactive process viewer'
package curl curl 8.17.0 'Command line tool for transferring files with URL syntax'
package openssl openssl 3.5.1 'Cryptographic library'
package procps-ng procps 4.0.7 'Utilities that give information about processes'
package procpz procps 4.0.7 'Utilities that give information about processes'
package procps procps 4.0.7 'Utilities that give information about processes'
package gnome-calculator gnome-calculator 49.1 'Application that solves mathematical equations'
package hello hello 2.12 'Program that produces a familiar, friendly greeting'
package nodejs nodejs 24.1 'Event-driven I/O framework for the V8 JavaScript engine, node.js'
package libsigcxx libsigc++ 3.6 'Typesafe callback system'
package brackets brackets 1.0 'Editor [discontinued] for *'
package python314Packages.requests python3.14-requests 2.32.5 'HTTP library for Python'
package python313Packages.requests python3.13-requests 2.32.5 'HTTP library for Python'
package python312Packages.requests python3.12-requests 2.31.0 'HTTP library for Python'
i=1
while [ $i -le 25 ]; do
  package "$(printf 'widget-%02d' $i)" "$(printf 'widget-%02d' $i)" 1.0 'A widget'
  i=$((i + 1))
done
if [ "$format" = published ]; then
  package libgizmo_4 gizmo 4.1 'A gadget'
  package gizmo_4 gizmo 4.1 'A gadget'
  package killall procps 4.0.7 'Part of procps'
  package 'rubyPackages.\"http_parser.rb\"' http_parser.rb 0.8 'Parser'
  package emacsPackages.benchstat benchstat 1.0 'Compare benchmarks'
  package emacsPackages.emacs-extra emacs-extra 2.0 'Extras for Emacs'
  printf '},"version":2'
fi
printf '}\n'
