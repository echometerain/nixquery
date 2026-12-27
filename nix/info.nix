# Details of one package, as "<field> <value>" rows. Prints nothing if it does not exist.
# With "paths", also its store paths, which can take a second more: Nix has to work out how to
# build it: "path" for each output, and "install" for those that a profile would get. "fullname" is its name with the version, and each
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
  # A name can have a dot in it, as rubyPackages."http_parser.rb" has, with or without the quotes.
  # So if the first part leads to no package, it is tried together with the next ones.
  words = builtins.filter builtins.isString (builtins.split "\\." (builtins.replaceStrings [ "\"" ] [ "" ] name));
  find = s: words: let
      count = builtins.length words;
      part = from: length: builtins.genList (i: builtins.elemAt words (from + i)) length;
      under = n: let a = builtins.concatStringsSep "." (part 0 n); in
        if builtins.isAttrs s && s ? ${a} then find s.${a} (part n (count - n)) else { };
      found = builtins.filter c.isPackage (builtins.genList (i: under (i + 1)) count);
    in if count == 0 then s else if found == [ ] then { } else builtins.head found;
  p = find root words;
  meta = p.meta or { };
  first = v: if builtins.isList v then (if v == [ ] then "" else builtins.head v) else v;
  licence = l: if builtins.isList l then builtins.concatStringsSep ", " (map licence l)
    else if l ? licenses then builtins.concatStringsSep " ${l.operator or "AND"} "
      (map (part: if part ? licenses then "(${licence part})" else licence part) l.licenses)
    else if l ? exception then "${licence l.license} ${l.operator or "WITH"} ${licence l.exception}"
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
  + (if paths == "" then "" else builtins.concatStringsSep "" (map (o: c.row [ "path" o ]) (c.outputPaths p)
    ++ map (o: c.row [ "install" o ]) (c.installedPaths p)))
