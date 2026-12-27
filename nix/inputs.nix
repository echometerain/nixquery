# The packages that the inputs of a system configuration flake offer. Rows:
#   pkg <input>#<name> pname version description
#   path <store path> <input>#<name>
{ flake }:
let
  c = import ./common.nix;
  f = builtins.getFlake flake;
  system = builtins.currentSystem;

  packages = input: f.inputs.${input}.packages.${system} or { };
  inputs = builtins.attrNames (f.inputs or { });
  count = builtins.foldl' (sum: input: sum + builtins.length (builtins.attrNames (packages input))) 0 inputs;

  fromInput = input: let
    ps = packages input;
    real = builtins.filter (n: n != "default" && c.isPackage ps.${n}) (builtins.attrNames ps);
    known = builtins.concatMap (n: c.outputPaths ps.${n}) real;
    extra = if ps ? default && c.isPackage ps.default
      && !(builtins.any (p: builtins.elem p known) (c.outputPaths ps.default)) then [ "default" ] else [ ];
    line = n: let p = ps.${n}; id = "${input}#${n}"; in c.step (c.try "" (
      c.row [ "pkg" id (p.pname or p.name or n) (p.version or "") (p.meta.description or "") ]
      + builtins.concatStringsSep "" (map (o: c.row [ "path" o id ]) (c.outputPaths p))));
  in builtins.concatStringsSep "" (map line (real ++ extra));
in c.steps count (builtins.concatStringsSep "" (map fromInput inputs))
