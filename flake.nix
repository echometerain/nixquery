{
  description = "Answers the questions apt list, apt search and apt-cache answer, for Nix";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" "aarch64-darwin" ];
      eachSystem = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
      # For uncommitted changes, the hash of the source.
      commit = self.rev or "dirty-${builtins.replaceStrings [ "/" "+" "=" ] [ "_" "-" "" ] self.narHash}";
    in {
      packages = eachSystem (pkgs: {
        default = pkgs.callPackage ./nix/package.nix { inherit commit; };
      });

      checks = eachSystem (pkgs: {
        default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      } // nixpkgs.lib.optionalAttrs (pkgs.stdenv.hostPlatform.system == "x86_64-linux") {
        module = import ./tests/module.nix { inherit pkgs self; };
      });

      # Install n$, and update its list of installed packages after every rebuild.
      nixosModules.default = import ./nix/module-nixos.nix self;
      homeModules.default = import ./nix/module-home.nix self;

      overlays.default = final: _: {
        nixquery = final.callPackage ./nix/package.nix { inherit commit; };
      };

      devShells = eachSystem (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.default ];
          packages = [ pkgs.clang-tools ]
            ++ pkgs.lib.optional pkgs.stdenv.hostPlatform.isLinux pkgs.valgrind;
        };
      });
    };
}
