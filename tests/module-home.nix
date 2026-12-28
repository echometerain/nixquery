# Runs the Home Manager module in a virtual machine, with Home Manager by itself: a switch must
# update the list of installed packages, and succeed even if that fails; a dry run must not.
# Home Manager comes from tests/system, so that nixquery's own flake does not need it:
#   nix build --impure --file tests/module-home.nix
let
  self = builtins.getFlake "git+file://${toString ../.}";
  inherit ((builtins.getFlake (toString ./system)).inputs) nixpkgs home-manager;
  pkgs = nixpkgs.legacyPackages.x86_64-linux;
  # Records how it was run, then fails.
  recorder = pkgs.writeShellScriptBin "n$" ''
    echo "$(id -un) $*" >> ~/ran
    command -v nix-store nix-instantiate >> ~/ran
    exit 2
  '';
  home = home-manager.lib.homeManagerConfiguration {
    inherit pkgs;
    modules = [
      self.homeModules.default
      {
        home = { username = "alice"; homeDirectory = "/home/alice"; stateVersion = pkgs.lib.trivial.release; };
        manual.manpages.enable = false;
        programs.nixquery = { enable = true; package = recorder // { meta.mainProgram = "n$"; }; };
      }
    ];
  };
in
# With its default package, the module must at least evaluate.
assert (home.extendModules { modules = [ { programs.nixquery.package = pkgs.lib.mkForce
  self.packages.x86_64-linux.default; } ]; }).activationPackage.drvPath != "";
pkgs.testers.runNixOSTest {
  name = "nixquery-module-home";
  nodes.machine = {
    users.users.alice = { isNormalUser = true; uid = 1000; };
    virtualisation.additionalPaths = [ home.activationPackage ];
    virtualisation.writableStore = true;
  };
  testScript = ''
    machine.wait_for_unit("multi-user.target")
    switch = "${home.activationPackage}/activate"
    machine.succeed(f"su - alice -c 'DRY_RUN=1 {switch}'")
    machine.sleep(3)
    machine.fail("test -e /home/alice/ran")
    machine.succeed(f"su - alice -c '{switch}'")
    machine.wait_until_succeeds("grep -q nix-instantiate /home/alice/ran", timeout=60)
    ran = machine.succeed("cat /home/alice/ran")
    assert ran.startswith("alice list\n"), ran
    assert "nix-store" in ran, ran
    machine.succeed("su - alice -c 'command -v \"n$\"'")
  '';
}
