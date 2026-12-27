# nixquery

**Ask Nix anything. Change nothing.**

`n$` tells you what you have, what you could have, and what needs what: `apt list`,
`apt search` and `apt show`, for Nix. It is read-only, so it never installs, removes or
builds packages.

| Command | What it answers |
|---|---|
| `n$ list [PATTERN]` | What is installed? |
| `n$ list --manual` | What did I choose myself? |
| `n$ list --deps` | What is installed, including dependencies? |
| `n$ search WORD...` | What packages are there? |
| `n$ search --update` | The same, with a fresh package list; needed with a custom nixpkgs or outside NixOS |
| `n$ info PACKAGE` | What is this package? |
| `n$ has NAME` | Which installed package gives me this command or desktop entry? |
| `n$ deps PACKAGE` | What does it need? |
| `n$ used-by PACKAGE` | What needs it? |
| `n$ path PACKAGE` | Where is it in the store? |
| `n$ config` | Which configuration and nixpkgs are used? |
| `n$` | Which commands are there? |

**Using fish?** `$` is special there, so type `nqr` instead of `n$`. It is the same program,
and works in every shell.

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

**Find a package**, even if you misspell it:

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

**Search inside a set**, such as `emacsPackages`:

```console
$ n$ search emacsPackages.magit --limit 3
emacsPackages.magit                 20261024.1444
emacsPackages.magit-annex           20260315.126
emacsPackages.magit-browse-commit   20260412.1414
40 more; use --all or --limit N
```

**See what is installed.** Packages you did not choose yourself are marked `automatic`:

```console
$ n$ list 'c*'
cowsay   3.8.4
cups     2.4.20   automatic
```

**Find out where a command comes from**, and which copies it hides:

```console
$ n$ has uptime
coreutils-full   9.12    bin/uptime
procps           4.0.7   bin/uptime   hidden
```

**Look before you install:**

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

**Find out why something is on your system:**

```console
$ n$ used-by jq
dunst           1.13.2
home-manager    0-unstable-2026-08-06
hyprshot        1.3.0
nixos-install
nixos-option    26.11
xdg-utils       1.2.1
```

**Use a package's path in a script:**

```console
$ n$ path firefox
/nix/store/3sr8hf058yb8x7z9dkq1kpd6dnl3v34v-firefox-162.0.1

$ "$(n$ path firefox)/bin/firefox" --version
Mozilla Firefox 162.0.1
```

**Feed another program.** When piped, results are separated by tabs and never cut:

```console
$ n$ list --manual | cut -f 1 > my-packages.txt
```

**Use a configuration that is not in `/etc/nixos`:**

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
