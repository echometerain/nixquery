# Home Manager: installs n$ and updates its list of installed packages after every switch.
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
    home.packages = [ cfg.package ];

    # In the background, so that the switch does not wait. Does nothing if the profiles have
    # not changed.
    home.activation.nixquery = lib.hm.dag.entryAfter [ "installPackages" "linkGeneration" ] ''
      if [[ ! -v DRY_RUN ]]; then
        ${pkgs.coreutils}/bin/nohup ${pkgs.coreutils}/bin/nice -n 19 \
          ${lib.escapeShellArg (lib.getExe cfg.package)} list > /dev/null 2>&1 < /dev/null &
      fi
    '';
  };
}
