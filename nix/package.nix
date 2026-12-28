{
  lib,
  stdenv,
  meson,
  ninja,
  pkg-config,
  brotli,
  curl,
  yyjson,
  commit ? "", # of nixquery itself, if known
}:

stdenv.mkDerivation {
  pname = "nixquery";
  version = "0.1.0";

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../meson.build
      ../meson.options
      ../include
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
    curl
    yyjson
  ];

  # Warnings stop the build only during development.
  mesonFlags = [ "-Dwerror=false" (lib.mesonOption "commit" commit) ];

  doCheck = true;

  meta = {
    description = "Command-line tool to list, search and inspect Nix packages";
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
