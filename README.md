# nixquery - n$

Blazingly fast 🚀 Nix package search

| Command | Description |
|---|---|
| `n$ list [PATTERN]` | List all installed packages |
| `n$ list --manual` | List manually installed packages |
| `n$ list --deps` | List installed packages and their dependencies |
| `n$ list --size` | List the largest packages first |
| `n$ list --set` | Group installed packages by package set |
| `n$ list --source` | Group installed packages by where they come from |
| `n$ search WORD...` | Search all available packages |
| `n$ search --update` | Update the package list (required for a custom nixpkgs or outside NixOS) |

| Command | Description |
|---|---|
| `n$ info PACKAGE` | Show package details |
| `n$ has NAME` | Find the installed package that provides a binary or a desktop entry |
| `n$ deps PACKAGE` | List a package's direct dependencies |
| `n$ deps-on PACKAGE` | List what depends on a package |
| `n$ path PACKAGE` | Print an installed package's store path |
| `n$ config` | Show or change settings |
| `n$` | Show help |

**Using fish?** `$` is special there, so type `nqr` instead of `n$`

## Use cases

**Search for a package**, with typo correction:

```console
$ n$ search json viewer --limit 2
fblog   4.17.0
  Small command-line JSON log viewer
fx      40.0.2
  Terminal JSON viewer
2 more; use --all or --limit N

$ n$ search firefx
No match for "firefx". Similar names:
firefox   162.0.1   [installed]
  Web browser built from Firefox source tree
```

**Search within a package set:**

```console
$ n$ search emacsPackages.magit --limit 3
emacsPackages.magit                 20261024.1444
emacsPackages.magit-annex           20260315.126
emacsPackages.magit-browse-commit   20260412.1414
40 more; use --all or --limit N
```

**List installed packages.** Manually installed ones are marked `*`:

```console
$ n$ list 'c*'
cowsay   3.8.4    *   51.2 KiB   pkgs   system
cups     2.4.20       8.9 MiB    pkgs   system
```

**Find which package provides a command**, including hidden duplicates:

```console
$ n$ has uptime
coreutils-full   9.12    bin/uptime
procps           4.0.7   bin/uptime   hidden
```

**Show package details:**

```console
$ n$ info ripgrep
name                 ripgrep
version              15.2.0
description          Utility that combines the usability of The Silver Searcher with the raw speed of grep
homepage             https://github.com/BurntSushi/ripgrep
licence              Unlicense OR MIT
command              rg
from                 nixpkgs
installed            yes, manual
binaries             rg
path                 /nix/store/y6aiwsx3n0z6nnbg0bcmg3dz9va2sd5p-ripgrep-15.2.0
size                 6.7 MiB
with dependencies    55.7 MiB
depends on           gcc 16.2.0 (lib), glibc 2.44-79, pcre2 10.49
build dependencies   auditable-cargo 1.99.1, cargo 1.99.1, pcre2 10.49, pkg-config-wrapper 0.29.2,
                     rustc-wrapper 1.99.1
dependent            claude-code 2.1.331, opencode 2.3.0, vscode 1.150.0
```

**List what depends on a package:**

```console
$ n$ deps-on jq
dunst           1.13.2                  [in profile]
home-manager    0-unstable-2026-08-06   [in profile]
hyprshot        1.3.0                   [in profile]
nixos-install                           [in profile]
nixos-option    26.11                   [in profile]
xdg-utils       1.2.1                   [in profile]
```

**Use a store path in a script:**

```console
$ n$ path firefox
/nix/store/3sr8hf058yb8x7z9dkq1kpd6dnl3v34v-firefox-162.0.1

$ "$(n$ path firefox)/bin/firefox" --version
Mozilla Firefox 162.0.1
```

**Export results.** Piped output is tab-separated and never truncated:

```console
$ n$ list --manual | cut -f 1 > my-packages.txt
```

**Set the location of the system configuration:**

```console
$ n$ config --flake ~/dotfiles
flake   /home/me/dotfiles
```

`man 'n$'` describes every option, field and exit code.

## Install

Works on NixOS, other Linux distributions with Nix (including WSL), and macOS on Apple
silicon.

Try it without installing:

```sh
nix run github:echometerain/nixquery -- list
```

Add it to your profile:

```sh
nix profile install github:echometerain/nixquery
```

Or use the module for NixOS or Home Manager. It also updates the list of installed packages
after every rebuild, so that `n$ list` is always instant. Add the input to your flake:

```nix
inputs.nixquery.url = "github:echometerain/nixquery";
```

Then, in a module that receives `inputs`:

```nix
{ inputs, ... }:
{
  imports = [ inputs.nixquery.nixosModules.default ]; # or homeModules.default
  programs.nixquery.enable = true;
}
```

There is also `overlays.default`, which adds `pkgs.nixquery`.

## Develop

```sh
nix develop
meson setup build && meson test -C build
```

[docs/behavior.md](docs/behavior.md) explains how `n$` decides what to show, and its limits. The
design is described in `docs/specs`.

## Licence

MIT
