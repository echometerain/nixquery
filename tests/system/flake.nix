{
  description = "A small system configuration, for tests/real.sh";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";
    home-manager = {
      url = "github:nix-community/home-manager/release-26.11";
      inputs.nixpkgs.follows = "nixpkgs";
    };
  };

  outputs = { nixpkgs, home-manager, ... }:
    let
      system = "x86_64-linux"; # only evaluated, so this works on every system
      release = nixpkgs.lib.trivial.release;
    in {
      # NixOS with Home Manager in it
      nixosConfigurations.machine = nixpkgs.lib.nixosSystem {
        modules = [
          home-manager.nixosModules.home-manager
          ({ pkgs, ... }: {
            nixpkgs.hostPlatform = system;
            system.stateVersion = release;
            boot.isContainer = true; # needs no disk or boot loader
            environment.systemPackages = [
              pkgs.hello
              pkgs.kdePackages.kcalc
              home-manager.packages.${pkgs.stdenv.hostPlatform.system}.home-manager
            ];
            programs.git.enable = true;
            users.users.alice = { isNormalUser = true; packages = [ pkgs.jq ]; };
            home-manager.useGlobalPkgs = true;
            home-manager.users.alice = {
              home.stateVersion = release;
              home.packages = [ pkgs.ripgrep ];
              programs.bat.enable = true;
            };
          })
        ];
      };

      # Home Manager by itself
      homeConfigurations.bob = home-manager.lib.homeManagerConfiguration {
        pkgs = nixpkgs.legacyPackages.${system};
        modules = [
          ({ pkgs, ... }: {
            home = { username = "bob"; homeDirectory = "/home/bob"; stateVersion = release; packages = [ pkgs.fd ]; };
            programs.bat.enable = true;
          })
        ];
      };
    };
}
