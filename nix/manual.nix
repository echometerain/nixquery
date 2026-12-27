# The packages of a system configuration flake: which ones are manually installed, and where
# each one comes from. Rows:
#   manual <name> <pname>
#   from <name> <pname> <flake input> <package set>      (either may be empty: unknown)
#   unused system|home <store path>...                   (one per output; it is not in a profile)
#   known system|home      (that part of the configuration could be read)
# Store paths are used only for the few packages that are not in "installed", the names in the
# profiles, one per line: Nix would have to work out how to build everything, which takes three
# times as long.
{ flake, host, user, installed ? "" }:
let
  c = import ./common.nix;
  f = builtins.getFlake flake;
  system = builtins.currentSystem;

  cfg = f.nixosConfigurations.${host} or f.darwinConfigurations.${host} or null;
  home = f.homeConfigurations."${user}@${host}" or f.homeConfigurations.${user} or null;
  opts = if cfg == null then { } else cfg.options;
  homeOpts = if home != null then home.options
    else opts.home-manager.users.valueMeta.attrs.${user}.configuration.options or { };
  userOpts = opts.users.users.valueMeta.attrs.${user}.configuration.options or { };

  # Module collections whose packages count as automatic.
  inputs = builtins.attrNames (f.inputs or { });
  source = i: "${c.plain f.inputs.${i}.outPath}/";
  own = map source (builtins.filter (i: let v = f.inputs.${i}; in
    v ? nixosModules.home-manager || v ? darwinModules.home-manager || v ? lib.darwinSystem) inputs);
  starts = prefix: s: builtins.substring 0 (builtins.stringLength prefix) s == prefix;
  automatic = file: builtins.match ".*/nixos/modules/.*" file != null || builtins.any (p: starts p file) own;

  nameOf = p: p.pname or p.name or "";
  # The same name, defined in the same place.
  same = p: q: c.try false (c.isPackage q && q.name == p.name && position q == position p);
  first = list: if list == [ ] then "" else builtins.head list;
  position = p: c.try "" (c.plain (p.meta.position or ""));

  # What the inputs offer, by pname.
  offered = builtins.groupBy (o: o.pname) (builtins.concatMap (input:
    let ps = c.try { } (builtins.mapAttrs (n: p: { inherit input; pname = nameOf p; })
          (f.inputs.${input}.packages.${system} or { }));
    in map (n: ps.${n} // { package = f.inputs.${input}.packages.${system}.${n}; }) (builtins.attrNames ps)) inputs);
  # The input that offers this package, else the one whose source defines it.
  inputOf = p: let offers = builtins.filter (o: same p o.package) (offered.${nameOf p} or [ ]); in
    if offers != [ ] then (builtins.head offers).input
    else first (builtins.filter (i: starts (source i) (position p)) inputs);

  # The set in which the package has its own name; "pkgs" is the top level.
  pkgs = cfg.pkgs or home.pkgs or { };
  sets = [
    "kdePackages" "python3Packages" "gnomeExtensions" "emacsPackages" "vimPlugins" "tmuxPlugins" "fishPlugins"
    "perlPackages" "haskellPackages" "luaPackages" "rPackages" "linuxPackages" "llvmPackages" "gst_all_1"
    "jetbrains" "nerd-fonts" "hunspellDicts" "aspellDicts" "libsForQt5" "qt6"
  ];
  setOf = p: let
      name = nameOf p;
      has = s: n: c.try false (pkgs ? ${s}.${n}) && same p pkgs.${s}.${n};
      plugin = builtins.match "tmuxplugin-(.*)" name;
    in
    if builtins.match ".*/pkgs/by-name/.*" (position p) != null || same p (pkgs.${name} or null) then "pkgs"
    else if plugin != null && has "tmuxPlugins" (first plugin) then "tmuxPlugins"
    else let found = builtins.filter (s: has s name) sets; in
      if found == [ ] && builtins.any (n: same p (pkgs.${n} or null)) (shorterNames p) then "pkgs"
      else first found;
  # Attributes that a wrapper may have: "gcc-wrapper-14.4.0" is gcc or gcc14, "killall-psmisc-23.7" is killall.
  shorterNames = p: let
      parsed = builtins.parseDrvName (c.plain p.name);
      words = builtins.filter builtins.isString (builtins.split "-" parsed.name);
      starts = builtins.genList (i: builtins.concatStringsSep "-" (builtins.genList (builtins.elemAt words) (i + 1)))
        (builtins.length words - 1);
      major = first (builtins.splitVersion parsed.version);
    in builtins.concatMap (n: [ n ] ++ (if major == "" then [ ] else [ "${n}${major}" "${n}_${major}" ])) starts;

  chosen = option: builtins.concatMap (d: builtins.concatMap (package:
      [ { inherit package; manual = !automatic (toString d.file); } ]
      ++ map (package: { inherit package; manual = false; }) (brought package))
    (builtins.filter c.isPackage d.value)) (option.definitionsWithLocations or [ ]);
  # The packages that this one brings into the profile, such as kpmcore with partitionmanager.
  brought = p: let
      tried = builtins.tryEval (p.propagatedUserEnvPkgs or [ ]);
      direct = if tried.success && builtins.isList tried.value then builtins.filter c.isPackage tried.value else [ ];
    in direct ++ builtins.concatMap brought direct;
  describe = { package, manual }: let names = [ (c.plain (package.name or "")) (nameOf package) ]; in
    (if manual then c.row ([ "manual" ] ++ names) else "")
      + c.row ([ "from" ] ++ names ++ [ (inputOf package) (setOf package) ]);

  isInstalled = let names = builtins.listToAttrs (map (name: { inherit name; value = true; })
      (builtins.filter builtins.isString (builtins.split "\n" installed)));
    in p: names ? ${c.plain (p.name or "")};
  # The outputs that a profile would get.
  outputsOf = p: c.try [ ] (map c.plain (if p.outputSpecified or false then [ p.outPath ]
    else map (o: p.${o}.outPath) (p.meta.outputsToInstall or [ "out" ])));
  unused = origin: packages: builtins.concatStringsSep "" (map ({ package, ... }:
    let paths = outputsOf package; in if paths == [ ] then "" else c.row ([ "unused" origin ] ++ paths))
    (builtins.filter ({ package, ... }: !isInstalled package) packages));

  systemOption = opts.environment.systemPackages or null;
  homeOption = homeOpts.home.packages or null;
  systemPackages = (if systemOption == null then [ ] else chosen systemOption)
    ++ (if userOpts ? packages then chosen userOpts.packages else [ ]);
  homePackages = if homeOption == null then [ ] else chosen homeOption;
in builtins.concatStringsSep "" (map describe (systemPackages ++ homePackages))
  + unused "system" systemPackages + unused "home" homePackages
  + (if systemOption == null then "" else c.row [ "known" "system" ])
  + (if homeOption == null then "" else c.row [ "known" "home" ])
