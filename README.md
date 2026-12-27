# nixquery - n$

Blazingly fast 🚀 Nix package search

| Command | Description |
|---|---|
| `n$ list [PATTERN]` | List installed packages |
| `n$ list --manual` | List only packages chosen by hand |
| `n$ list --deps` | List installed packages and their dependencies |
| `n$ search WORD...` | Search all available packages |
| `n$ search --update` | Update the package list (required for a custom nixpkgs or outside NixOS) |
| `n$ info PACKAGE` | Show package details |
| `n$ has NAME` | Find the installed package that provides a command or desktop entry |
| `n$ deps PACKAGE` | List a package's direct dependencies |
| `n$ used-by PACKAGE` | List what depends on a package |
| `n$ path PACKAGE` | Print an installed package's store path |
| `n$ config` | Show or change settings |
| `n$` | Show help |

**Using fish?** `$` is special there, so type `nqr` instead of `n$`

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

**List installed packages.** Those not chosen by hand are marked `automatic`:

```console
$ n$ list 'c*'
cowsay   3.8.4
cups     2.4.20   automatic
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
name          ripgrep
version       15.2.0
description   Utility that combines the usability of The Silver Searcher with the raw speed of grep
homepage      https://github.com/BurntSushi/ripgrep
licence       Unlicense OR MIT
command       rg
from          nixpkgs
installed     yes, by hand
```

**List what depends on a package:**

```console
$ n$ used-by jq
dunst           1.13.2
home-manager    0-unstable-2026-08-06
hyprshot        1.3.0
nixos-install
nixos-option    26.11
xdg-utils       1.2.1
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

## Develop

```sh
nix develop
meson setup build && meson test -C build
```

The design is described in `docs/specs`.

## Licence

MIT
