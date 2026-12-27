# Store paths of the given attributes (one attribute per line), as "<store path> <attribute>" rows.
{ nixpkgs, attrs }:
let
  c = import ./common.nix;
  pkgs = (builtins.getFlake nixpkgs).legacyPackages.${builtins.currentSystem};
  names = builtins.filter (n: builtins.isString n && n != "") (builtins.split "\n" attrs);
  find = n: builtins.foldl' (s: a: s.${a} or { }) pkgs (builtins.filter builtins.isString (builtins.split "\\." n));
in builtins.concatStringsSep "" (builtins.concatMap (n: let p = find n; in
  if c.isPackage p then map (o: c.row [ o n ]) (c.outputPaths p) else [ ]) names)
