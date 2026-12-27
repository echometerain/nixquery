# Packages in one nixpkgs set, as "<attribute> <pname> <version> <description>" rows.
{ nixpkgs, set }:
let
  c = import ./common.nix;
  s = (builtins.getFlake nixpkgs).legacyPackages.${builtins.currentSystem}.${set};
  line = n: let p = s.${n}; in if !c.isPackage p then "" else
    c.try "" (c.row [ "${set}.${n}" (p.pname or p.name or n) (p.version or "") (p.meta.description or "") ]);
in builtins.concatStringsSep "" (map line (builtins.attrNames s))
