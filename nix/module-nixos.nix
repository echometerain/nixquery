# NixOS: installs n$ and updates its list of installed packages after every rebuild.
self:
{ config, lib, pkgs, ... }:
let cfg = config.programs.nixquery;
in {
  options.programs.nixquery = {
    enable = lib.mkEnableOption "n$, which lists, searches and explains Nix packages";
    package = lib.mkOption {
      type = lib.types.package;
      default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      defaultText = lib.literalExpression "nixquery's own package";
      description = "The package that provides n$.";
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ cfg.package ];

    # Does nothing if the profiles have not changed.
    systemd.user.services.nixquery-installed = {
      description = "Update n$'s list of installed packages";
      path = [ config.nix.package ];
      serviceConfig = {
        Type = "oneshot";
        Nice = 19;
        IOSchedulingClass = "idle";
      };
      script = "exec ${lib.escapeShellArg (lib.getExe cfg.package)} list > /dev/null";
    };

    # Runs for each logged-in user at every switch, and at login. The rebuild does not wait.
    system.userActivationScripts.nixquery =
      "${config.systemd.package}/bin/systemctl --user start --no-block nixquery-installed.service || true";
  };
}
