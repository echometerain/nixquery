# nixquery

`n$` answers the questions `apt list`, `apt search` and `apt-cache` answer, for Nix.

It is read-only: it never installs, removes or builds packages, and never changes a
profile or configuration. It works on NixOS, on other Linux distributions with Nix
(including WSL), and on macOS (Apple silicon), with or without nix-darwin.

## Install

Try it without installing:

```sh
nix run github:echometerain/nixquery -- list
```

Add it to your profile:

```sh
nix profile install github:echometerain/nixquery
```

Or add it to a flake configuration:

```nix
{
  inputs.nixquery.url = "github:echometerain/nixquery";

  # then, in a NixOS or nix-darwin module that receives `inputs` and `pkgs`:
  environment.systemPackages = [
    inputs.nixquery.packages.${pkgs.stdenv.hostPlatform.system}.default
  ];
}
```

The flake also has `overlays.default`, which adds `pkgs.nixquery`, and two modules. These
install `n$` and update its list of installed packages after every rebuild, so that
`n$ list` never has to:

```nix
# NixOS
imports = [ inputs.nixquery.nixosModules.default ];
programs.nixquery.enable = true;

# Home Manager, on Linux or macOS
imports = [ inputs.nixquery.homeModules.default ];
programs.nixquery.enable = true;
```

Without a module, `n$ list` notices changes itself, also those made by `nix-env` and
`nix profile`. It then takes a few seconds, once per rebuild.

## Use

`n$` alone shows a short description of every command.

Search all available packages:

```console
$ n$ search ripgrep --limit 1
ripgrep   15.2.0   [installed]
  Utility that combines the usability of The Silver Searcher with the raw spe…
```

On NixOS the first search downloads the package list published for your system's nixpkgs
(10 MB), and later ones work offline until that nixpkgs changes. With another nixpkgs, or on
other systems, run `n$ search --update` to read the list from Nix; every search then says how
old it is.

List what is installed, or only what you chose yourself:

```console
$ n$ list 'c*'
cowsay   3.8.4
cups     2.4.20   automatic
$ n$ list --manual
```

Find which installed package provides a command or a desktop entry:

```console
$ n$ has uptime
coreutils-full   9.12    bin/uptime
procps           4.0.7   bin/uptime   hidden
```

Show a package's details, what it needs, and what needs it:

```console
$ n$ info ripgrep
$ n$ deps ripgrep
$ n$ used-by openssl
```

Use an installed package's store path in a script:

```sh
"$(n$ path firefox)/bin/firefox"
```

Show or change where the system configuration and nixpkgs are:

```console
$ n$ config
flake     /etc/nixos   (default)
nixpkgs   nixpkgs      (default)
$ n$ config --flake ~/dotfiles
```

In fish, write `'n$'` with quotes; bash, zsh and sh need none.

When piped, results are tab-separated and nothing is cut. `man 'n$'` describes
everything, including the fields and the exit codes.

## Develop

```sh
nix develop
meson setup build && meson test -C build
```

The design is described in `docs/specs`.

## Licence

MIT
