{
  lib,
  stdenv,
  meson,
  ninja,
  pkg-config,
  leveldb,
  cjson,
}:

stdenv.mkDerivation {
  pname = "nixquery";
  version = "0.1.0";

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../meson.build
      ../src
      ../man
      ../completions
      ./common.nix
      ./info.nix
      ./paths.nix
      ./set.nix
      ./system.nix
      ../tests
    ];
  };

  strictDeps = true;

  nativeBuildInputs = [
    meson
    ninja
    pkg-config
  ];

  buildInputs = [
    leveldb
    cjson
  ];

  # Warnings stop the build only during development.
  mesonFlags = [ "-Dwerror=false" ];

  doCheck = true;

  meta = {
    description = "Lists, searches and explains Nix packages, like apt list and apt search";
    homepage = "https://github.com/OWNER/nixquery";
    license = lib.licenses.mit;
    maintainers = [ ];
    mainProgram = "n$";
    platforms = [
      "x86_64-linux"
      "aarch64-linux"
      "aarch64-darwin"
    ];
  };
}
