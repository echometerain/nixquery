# Runs the NixOS module in a virtual machine: a rebuild must update the list of installed
# packages as the user, and succeed even if that fails.
{ pkgs, self }:
let
  # Records how it was run, then fails.
  recorder = pkgs.writeShellScriptBin "n$" ''
    echo "$(id -un) $*" >> ~/ran
    command -v nix-store nix-instantiate >> ~/ran
    exit 2
  '';
in pkgs.testers.runNixOSTest {
  name = "nixquery-module";
  nodes.machine = {
    imports = [ self.nixosModules.default ];
    system.switch.enable = true; # left out of test machines otherwise
    programs.nixquery = { enable = true; package = recorder // { meta.mainProgram = "n$"; }; };
    users.users.alice = { isNormalUser = true; uid = 1000; };
    services.getty.autologinUser = "alice";
  };
  testScript = ''
    machine.wait_for_unit("multi-user.target")
    machine.wait_for_unit("user@1000.service")
    machine.wait_until_succeeds("test -s /home/alice/ran", timeout=60)
    machine.succeed("rm /home/alice/ran")
    machine.succeed("/run/current-system/bin/switch-to-configuration test")
    machine.wait_until_succeeds("grep -q nix-instantiate /home/alice/ran", timeout=60)
    ran = machine.succeed("cat /home/alice/ran")
    assert ran.startswith("alice list\n"), ran
    assert "nix-store" in ran, ran
    machine.fail("test -e /root/ran")
  '';
}
