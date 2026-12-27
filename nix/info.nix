# Details of one package, as "<field> <value>" rows. Prints nothing if it does not exist.
# With "paths", also its store paths, which can take a second more: Nix has to work out how to
# build it. "fullname" is its name with the version, and each
# "build" row the name and version of a package that it declares for building.
# attr is "<attribute>" from nixpkgs, or "<input>#<name>" from the configuration flake.
{ nixpkgs, flake, attr, paths ? "" }:
let
  c = import ./common.nix;
  system = builtins.currentSystem;
  parts = builtins.match "([^#]+)#(.+)" attr;
  root = if parts == null then (builtins.getFlake nixpkgs).legacyPackages.${system}
    else (builtins.getFlake flake).inputs.${builtins.head parts}.packages.${system} or { };
  name = if parts == null then attr else builtins.elemAt parts 1;
  p = builtins.foldl' (s: a: s.${a} or { }) root (builtins.filter builtins.isString (builtins.split "\\." name));
  meta = p.meta or { };
  first = v: if builtins.isList v then (if v == [ ] then "" else builtins.head v) else v;
  licence = l: if builtins.isList l then builtins.concatStringsSep ", " (map licence l)
    else if l ? licenses then builtins.concatStringsSep " ${l.operator or "AND"} " (map licence l.licenses)
    else if builtins.isAttrs l then l.spdxId or l.shortName or l.fullName or "unknown" else toString l;
  field = label: value: let v = c.try "" value; in if v == "" then "" else c.row [ label v ];
  # Setup scripts, such as cargo-build-hook.sh, are in these lists too, but have no version.
  buildInputs = builtins.concatMap (list: c.try [ ] (map (d: c.plain (d.name or ""))
      (builtins.filter builtins.isAttrs (p.${list} or [ ]))))
    [ "depsBuildBuild" "nativeBuildInputs" "buildInputs" "propagatedNativeBuildInputs" "propagatedBuildInputs" ];
  build = name: let parsed = builtins.parseDrvName name; in
    if parsed.version == "" then "" else c.row [ "build" parsed.name parsed.version ];
in if !c.isPackage p then "" else
  field "fullname" (p.name or "") + field "version" (p.version or "") + field "description" (meta.description or "")
  + field "homepage" (first (meta.homepage or "")) + field "licence" (licence (meta.license or ""))
  + field "command" (meta.mainProgram or "") + builtins.concatStringsSep "" (map build buildInputs)
  + (if paths == "" then "" else builtins.concatStringsSep "" (map (o: c.row [ "path" o ]) (c.outputPaths p)))
