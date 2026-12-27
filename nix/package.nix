{
  lib,
  stdenv,
  meson,
  ninja,
  pkg-config,
  brotli,
  cjson,
  curl,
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
      ./inputs.nix
      ./manual.nix
      ./set.nix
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
    brotli
    cjson
    curl
  ];

  # Warnings stop the build only during development.
  mesonFlags = [ "-Dwerror=false" ];

  doCheck = true;

  meta = {
    description = "Lists, searches and explains Nix packages, like apt list and apt search";
    homepage = "https://github.com/echometerain/nixquery";
    license = lib.licenses.mit;
    maintainers = [
      {
        name = "echometerain";
        github = "echometerain";
        githubId = 70437021;
      }
    ];
    mainProgram = "n$";
    platforms = [
      "x86_64-linux"
      "aarch64-linux"
      "aarch64-darwin"
    ];
  };
}
