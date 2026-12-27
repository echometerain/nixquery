# What a system configuration flake says about packages. Rows:
#   pkg <input>#<name> pname version description
#   path <store path> <input>#<name>
#   manual <store path> <pname>
#   known system|home      (that part of the configuration could be read)
{ flake, host, user }:
let
  c = import ./common.nix;
  f = builtins.getFlake flake;
  system = builtins.currentSystem;

  fromInput = input: let
    ps = f.inputs.${input}.packages.${system} or { };
    real = builtins.filter (n: n != "default" && c.isPackage ps.${n}) (builtins.attrNames ps);
    known = builtins.concatMap (n: c.outputPaths ps.${n}) real;
    extra = if ps ? default && c.isPackage ps.default
      && !(builtins.any (p: builtins.elem p known) (c.outputPaths ps.default)) then [ "default" ] else [ ];
    line = n: let p = ps.${n}; id = "${input}#${n}"; in c.try "" (
      c.row [ "pkg" id (p.pname or p.name or n) (p.version or "") (p.meta.description or "") ]
      + builtins.concatStringsSep "" (map (o: c.row [ "path" o id ]) (c.outputPaths p)));
  in builtins.concatStringsSep "" (map line (real ++ extra));

  cfg = f.nixosConfigurations.${host} or f.darwinConfigurations.${host} or null;
  home = f.homeConfigurations."${user}@${host}" or f.homeConfigurations.${user} or null;
  opts = if cfg == null then { } else cfg.options;
  homeOpts = if home != null then home.options
    else opts.home-manager.users.valueMeta.attrs.${user}.configuration.options or { };
  userOpts = opts.users.users.valueMeta.attrs.${user}.configuration.options or { };

  # Module collections whose packages count as automatic.
  own = builtins.filter (p: p != null) (map (i: let v = f.inputs.${i}; in
    if v ? nixosModules.home-manager || v ? darwinModules.home-manager || v ? lib.darwinSystem
    then "${c.plain v.outPath}/" else null) (builtins.attrNames f.inputs));
  starts = prefix: s: builtins.substring 0 (builtins.stringLength prefix) s == prefix;
  automatic = file: builtins.match ".*/nixos/modules/.*" file != null || builtins.any (p: starts p file) own;
  manual = option: builtins.concatStringsSep "" (builtins.concatMap (d:
    if automatic (toString d.file) then [ ]
    else builtins.concatMap (p: map (o: c.row [ "manual" o (p.pname or p.name or "") ]) (c.outputPaths p)) d.value)
    (option.definitionsWithLocations or [ ]));
  part = label: option: if option == null then "" else manual option + c.row [ "known" label ];
in builtins.concatStringsSep "" (map fromInput (builtins.attrNames (f.inputs or { })))
  + part "system" (opts.environment.systemPackages or null)
  + (if userOpts ? packages then manual userOpts.packages else "")
  + part "home" (homeOpts.home.packages or null)
