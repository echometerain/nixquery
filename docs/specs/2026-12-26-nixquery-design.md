# nixquery: design

Status: approved 2026-12-26

`nixquery` is a small C program, run as `n$`, that answers the questions
`apt list`, `apt search` and `apt-cache` answer, for Nix.

**It is read-only.** It never installs, removes, builds or downloads packages, and
never changes a profile or configuration. The only files it writes are its own:
the index, written by `n$` with no arguments, and its settings, written by
`n$ config`.

## Goals

- List what is installed, and what was chosen by hand.
- Search all of nixpkgs in well under a second, offline.
- Find which installed package provides a command or a desktop entry.
- Show a package's details and dependencies.
- Print a package's store path for use in scripts.
- Work on NixOS, on other Linux distributions with Nix (including WSL), and on
  macOS with or without nix-darwin.
- Be simple, readable C.

## Non-goals

- Installing, upgrading or editing configuration.
- Finding files in packages that are not installed, or files other than commands
  and desktop entries (use `nix-locate`).
- Matching apt's options or output exactly.
- `apt list --upgradable`: Nix updates nixpkgs as a whole, not per package.

## Commands

| Command | Purpose | apt name, also accepted |
|---|---|---|
| `n$` | Update the index | `update` |
| `n$ list [PATTERN]` | List installed packages | `list --installed` |
| `n$ list --manual` | Only packages chosen by hand | `list --manual-installed` |
| `n$ list --deps` | Include dependencies | none |
| `n$ search WORD...` | Search all available packages | `search` |
| `n$ info PACKAGE` | Show a package's details | `show` |
| `n$ has NAME` | Find the installed package with a command or desktop entry | `provides` |
| `n$ deps PACKAGE` | What a package needs | `depends` |
| `n$ used-by PACKAGE` | Installed packages that need it | `rdepends` |
| `n$ path PACKAGE` | Print an installed package's store path | none |
| `n$ config` | Show or change settings | none |

The names in the last column work as aliases. They are listed in the man page but
not in `--help`. `--help` and `--version` work as usual, and an unknown command
prints the help text and exits with 2.

### n$ with no arguments

Like `yay`, running `n$` alone brings everything up to date. Here that means the
index only: packages are never upgraded. It shows each step as it runs and ends
with a summary:

```
$ n$
Packages             114,167 + 54,023 in extra sets
Flake inputs         10
Installed            393, 200 chosen by hand
Index updated in 31 s
```

It can be interrupted at any point; the old index stays in use. `n$ --if-needed`
does nothing if the index is up to date.

### config

```
$ n$ config
flake     /etc/nixos        (default)
nixpkgs   nixpkgs           (default)

$ n$ config --flake ~/dotfiles
flake     /home/me/dotfiles
Run n$ to update the index.
```

| Option | Meaning | Default |
|---|---|---|
| `--flake FLAKE` | System configuration, for manual packages and flake inputs | the first that exists of `/etc/nixos`, `/etc/nix-darwin` and `~/.config/home-manager` |
| `--nixpkgs FLAKE` | The nixpkgs to search | `nixpkgs` |

Both can be given at once, and the value `default` restores the default. Settings
are kept until changed, as `name=value` lines in
`${XDG_CONFIG_HOME:-~/.config}/nixquery/config`, so deleting the cache does not
lose them. Relative paths are stored as absolute ones. A value is checked with
`nix flake metadata` before it is saved; if that fails, nothing is changed.

### list

"Installed" means every package in an active profile, whether or not it was
chosen by hand. Packages the user did not choose are marked `automatic`.
Outputs of one package (`jq-bin`, `jq-man`) are merged into one line.

```
$ n$ list
cowsay      3.8.4
cups        2.4.20    automatic
ripgrep     15.2.0
```

`--deps` adds the dependencies, about 4,100 store paths on the development
machine. PATTERN is a case-insensitive substring of the name, or a glob if it
contains `*` or `?`.

### search

A package matches when every word matches it, ignoring case. How a word matches
depends on whether it contains a dot:

| Word | Top-level packages | Packages in sets |
|---|---|---|
| `emacs` | name or description | the package's own name only |
| `emacsPackages.ben` | no | set name matches the part before the last dot, own name the part after |

So `emacs` does not list everything in `emacsPackages`, but `emacspackages.ben`
finds `emacsPackages.benchstat`. A word ending in a dot lists the whole set.
Words such as `node.js` or `python3.14` contain a dot but name no set, so a word
with a dot also matches top-level names and descriptions that contain it literally.
Those results come last.

Order: exact name, name starts with, name contains, description only. Within
each group, top-level packages come first, then alphabetical.

```
$ n$ search ripgrep
ripgrep      15.2.0   [installed]
  Utility that combines the usability of The Silver Searcher with the raw…
repgrep      0.17.1
  Interactive replacer for ripgrep that makes it easy to find and replace…
```

**Typos.** Matching is by substring first. Only if nothing matches at all are
similar names shown, with a note saying so. A name is similar if it is within one
edit of the word (4 to 7 letters) or two (8 or more); shorter words are not
corrected. Swapping two neighbouring letters counts as one edit. For a word with a
dot, the set name and the package name are corrected separately, so
`emacspakages.ben` works. Measured: `firefx`, `ripgrpe` and `libreofice` each
give exactly one, correct, result in about 10 ms.

```
$ n$ search firefx
No match for "firefx". Similar names:
firefox      162.0.1  [installed]
```

**Limit.** On a terminal the first 20 results are shown, followed by a count:

```
298 more; use --all or --limit N
```

When piped, everything is printed unless `--limit` is given, so scripts never
lose results silently.

**Duplicates.** Several sets hold the same package (`python3Packages.requests`,
`python314Packages.requests`). Without a dot in the search, results with the same
own name and version are merged into the shortest attribute.

### has

Finds which installed package provides a command or desktop entry. NAME is matched
exactly against command names, and against desktop entry file names with or without
`.desktop`. If nothing matches exactly, desktop entries containing NAME are shown,
so `calculator` finds `org.gnome.Calculator.desktop`.

```
$ n$ has rg
ripgrep      15.2.0   bin/rg
```

Only files exposed to the user count: NAME must be in `bin` or `share/applications`
of a profile. That link leads to the package. Internal files, such as
`.firefox-wrapped`, are therefore not found, and neither are dependencies. The answer
is always current and no index is needed.

If other installed packages contain the same file but another one is used, they are
listed after it and marked `hidden`:

```
$ n$ has uptime
coreutils-full   9.12    bin/uptime
procps           4.0.7   bin/uptime   hidden
```

If nothing matches it says `no installed package provides "NAME"` and exits with 1.

### path

Prints the store path of an installed package, for use in scripts:

```
$ "$(n$ path firefox)/bin/firefox"
```

- PACKAGE must match exactly: an attribute name, or the name shown by `n$ list`.
  There is no typo matching and there are no suggestions.
- Only the path is written to stdout. If the package is not installed, nothing is
  written there, an error goes to stderr, and the exit code is 1.
- If several installed packages match, it prefers an exact attribute name, then a
  package chosen by hand, then the first profile in the order below, then the first
  store path alphabetically. A note on stderr says which one was used and what the
  others were. Without an index, which packages were chosen by hand is not known for
  system and Home Manager packages, so that step only recognises `nix profile` ones.
- For a package split into outputs, it prints the one containing `bin`, else the
  main one. `--output man` selects another.
- It reads the profiles directly, so it works without an index, though then only
  names shown by `n$ list` are recognised.

It never downloads a missing package; `nix build --no-link --print-out-paths` does
that.

### info, deps, used-by

`info` prints name, version, description, homepage, licence, main command, where
it comes from (nixpkgs or a flake input), whether it is installed and by hand,
and the installed version if it differs. It asks Nix directly (about 0.6 s), so
this data is not stored.

`deps` lists direct runtime dependencies. For a package that is not
installed it asks the binary cache, which needs internet.

`used-by` lists what depends directly on the package among everything the active
profiles need. Results that are not installed packages themselves are marked
`dependency`, and the package asked about may be one too (`n$ used-by openssl`).
Paths used only by old system generations are left out.

PACKAGE is an attribute name (`ripgrep`, `python3Packages.requests`). If it is
unknown, up to three similar names are suggested, using the typo rule above.

### Output rules

- On a terminal: aligned columns, colour, descriptions cut to the window width.
  `NO_COLOR` is respected.
- When piped: one line per result, tab-separated, no colour, nothing cut and no
  hints. Columns are documented in the man page and only ever added at the end.
- Results go to stdout. Hints, warnings and progress go to stderr.
- Exit codes: 0 found, 1 nothing found, 2 error.
- Errors say what to do next: `no index yet; run: n$`.

## How it works

Approach A was chosen: `n$` alone collects data by running Nix commands and
stores it in LevelDB; the other commands read LevelDB and the profiles.

### Approaches considered

| | Trade-off |
|---|---|
| **A. Nix commands + LevelDB (chosen)** | Simple code and fast lookups; needs `n$` after an upgrade |
| B. Nix C API + LevelDB | No JSON, but more code, tied to one Nix version |
| C. Nix commands + text file | Least code and no locking, but every lookup scans the file |

### Profiles

Each one that exists is used, in this order. Duplicate targets are skipped.

| Profile | Found on | Chosen by hand? |
|---|---|---|
| `/run/current-system/sw` | NixOS, nix-darwin | see "Manual packages" |
| `/etc/profiles/per-user/$USER` | NixOS, nix-darwin | see "Manual packages" |
| `~/.nix-profile`, `~/.local/state/nix/profile` | everywhere | yes, except Home Manager's packages: see "Manual packages" |
| `/nix/var/nix/profiles/default` | everywhere | no |

`nix-store -q --references` on the resolved profile gives its packages. A
reference named `home-manager-path` is a bundle, so it is replaced by its own
references. Generated entries such as `env-manifest.nix` are ignored.

### Index

LevelDB, at `${XDG_CACHE_HOME:-~/.cache}/nixquery/index`. Keys are plain text;
values are tab-separated fields.

| Key | Value |
|---|---|
| `meta:format` | Index layout version, for this program |
| `meta:flake`, `meta:nixpkgs` | Settings the index was built with |
| `meta:profiles` | Resolved profile paths, separated by `:` |
| `pkg:<attribute>` | pname, version, description. For a flake input the attribute is `<input>#<name>` |
| `path:<store path>` | attribute; installed packages only |
| `manual:<store path>` and `manual:<pname>` | empty |
| `known:system`, `known:home` | empty; present if that configuration could be read |

`search` scans `pkg:` (measured: 114,167
entries in about 50 ms; 5 MB on disk).

LevelDB lets only one process open a database at a time, so:

- Readers close it as soon as they have their results, before printing. If it is
  busy they retry for up to 2 seconds, then report it.
- `n$` builds `index.new`, then swaps it in by renaming. A failed update
  leaves the old index alone. Two updates cannot run together, since both need
  `index.new`.

If `meta:format` is unknown, commands ask for `n$`. If `meta:profiles`
differs from the active profiles, or a setting has changed, they still work and
print `index is out of date; run: n$`.

### Update steps (`n$` with no arguments)

1. **Packages.** `nix search nixpkgs ^ --json` (2 s when Nix has it cached,
   about 26 s after nixpkgs changes). Nix leaves some sets out of its search, so
   these are read with one evaluation each (about 5 s in total):
   `emacsPackages` (6,845), `rPackages` (35,146), `python3Packages` (11,674),
   `luaPackages` (212), `coqPackages` (116) and `beamPackages` (30). The list is a
   constant in `update.c`. A set that fails to evaluate is skipped with a warning.
2. **Installed packages.** Names alone are ambiguous: matching by name and version
   wrongly flags about 200 packages here, such as `btop-cuda`. So:
   - match on name and version to get candidates (597 here);
   - ask Nix for the store paths of just those, in one evaluation (6 to 24 s);
   - keep exact matches. This identified 503 of 534 paths. If several attributes
     share a path, take the shortest, then the first alphabetically.

   For a path with no exact match, use the attribute equal to its pname if there
   is one (a customised `neovim`). Otherwise show the name from the store path
   (`nixos-enter`).
3. **Flake inputs** and **manual packages**, when there is a system configuration
   (both described below).

If step 3 fails, for example offline, the update keeps the previous entries, warns,
and continues. Failure of step 1 or 2 stops the update.

Step 2 runs Nix with `NIXPKGS_ALLOW_UNFREE=1` and `--impure`, because otherwise
unfree packages have no store path.

**Staying read-only.** Expressions run with `nix-instantiate --eval --raw`, which
accepts arguments and does not write to the store. (`nix eval` writes a `.drv` file
for each store path it is asked for.) Running all of them left the store unchanged. One exception is outside our control: if Nix
does not yet have the nixpkgs source or a flake input, it downloads that source to
the store, as any Nix command would. On NixOS both are normally already there.

### System configuration

The configuration is a flake, set with `n$ config --flake`. The host name selects
the entry in `nixosConfigurations` or `darwinConfigurations`. For Home Manager used
by itself, `homeConfigurations` is searched for `USER@HOST`, then `USER`.

### Packages from other flake inputs

Two cases:

- **Installed** packages always appear in `list`, `has`, `path` and
  `used-by`, wherever they came from, because those read the profiles.
- **Not installed:** `n$` also indexes what each input of the configuration
  flake offers under `packages.<system>`, so `search` and `info` find it. These are
  shown as `zen-browser#twilight`. Reading them took 8 s here.

An input's `default` package is left out if it is also listed under a proper name.
Inputs that only offer `legacyPackages`, such as a second copy of nixpkgs, are not
indexed: that would duplicate over 100,000 entries.

A search word without a `#` matches the package's own name or description, not
the input's name. Typing `zen-browser#` lists everything from that input.

### Manual packages

A package is manual if a file outside the modules that come with NixOS, nix-darwin
or Home Manager added it to one of these options. Nix reports the file through each
option's `definitionsWithLocations`:

| Packages from | Option |
|---|---|
| NixOS, nix-darwin | `environment.systemPackages` |
| NixOS, nix-darwin, per user | `users.users.<user>.packages` |
| Home Manager inside a system configuration | `home.packages`, reached through `options.home-manager.users.valueMeta.attrs.<user>.configuration.options` |
| Home Manager by itself | `home.packages` in `homeConfigurations` |

Packages installed with `nix profile` are always manual. This includes packages
from other inputs. A package matches by store path or, if the configuration has
changed since the last rebuild, by pname.

Measured on the development machine: 200 of 201 system packages matched an
installed path (11 s), and reading Home Manager's took 2 s. Everything Home Manager
installs there comes from its own modules, so all of it is `automatic`.
`valueMeta` is a recent addition to nixpkgs; without it, Home Manager's packages
are listed without a mark, and the update says so.

If the configuration cannot be read, the update warns, `list` leaves out the
`automatic` mark for system packages, and `list --manual` says why it
cannot answer for them.

Known limits, to be stated in the man page:

- Programs enabled with an option (`programs.git.enable = true`) count as
  automatic, because a NixOS or Home Manager module adds the package.
- Configurations without flakes are not read in the first version.

## Supported systems

| System | Architectures |
|---|---|
| NixOS | x86_64, ARM |
| Other Linux, and WSL | x86_64, ARM |
| macOS, with or without nix-darwin | Apple silicon |

Every command works on all of them. LevelDB and cJSON support them too. Only NixOS
on x86_64 has been tried so far; the others are covered by the tests below. Intel
Macs are left out because the nixpkgs release in use no longer supports them.

What differs, and where it is handled:

- **Profiles** (`profiles.c`): profiles that do not exist are skipped.
- **Manual packages** (`update.c`): without a system configuration, everything in
  the user's profile was put there by the user, unless Home Manager did.
- **Host name:** on macOS a trailing `.local` is removed.
- **Nixpkgs version:** NixOS flake systems pin `nixpkgs` to the version in use.
  Elsewhere it usually means the latest unstable, so updating may download it and
  versions can be newer than what is installed. Installed packages then rarely
  match by store path and fall back to pname. `n$ config --nixpkgs FLAKE` selects
  another version.
- **Portability:** the code uses POSIX only: no `/proc` and no GNU-only functions.

Packages installed by apt, dnf or Homebrew are not shown.

## Code

C11, warnings as errors in development, no global mutable state. Aim for about
1,000 lines, and prefer clear code to clever code.

| File | Purpose |
|---|---|
| `main.c` | Argument parsing and the command table |
| `commands.c` | One function per command |
| `update.c` | Builds the index |
| `profiles.c` | Finds profiles and reads what is installed |
| `store_path.c` | Splits store paths into pname, version and output |
| `match.c` | Search matching, typo distance and ranking |
| `config.c` | Reads and writes the settings file |
| `db.c` | The only file that includes LevelDB |
| `index.c` | Opens the index and tells whether it is out of date |
| `str.c` | String and list helpers |
| `run.c` | Runs a program and returns its output |
| `ui.c` | Columns, colour, hints and errors |
| `nix/*.nix` | The Nix expressions for the update steps and `info` |

- `run.c` uses `fork` and `execvp` with an argument list. No shell is involved,
  so user input cannot be interpreted as commands.
- cJSON parses the output of `nix search`. Our own Nix
  expressions print tab-separated text instead.
- `nix/*.nix` files are installed to `share/nixquery` and found through a path
  set at compile time, so they can be read and tested by themselves.
- Tabs and newlines in descriptions are replaced by spaces when stored.
- Every Nix command is passed
  `--extra-experimental-features "nix-command flakes"`.

Build system: Meson, for its built-in tests and pkg-config
support.

## Packaging

The package, attribute and repository are called `nixquery`; the command is
`n$`. Nix does not allow `$` in a store path name, but it is fine as a file name.
A test package confirmed that `nix build`, `nix run` and `nix shell` all work
with `meta.mainProgram = "n$"`, and that `n$` needs no quoting in bash, zsh or
sh. The attribute `nixquery` is currently unused in nixpkgs.

One `package.nix` serves both the flake and nixpkgs. It:

- depends on LevelDB and cJSON;
- finds `nix` through `PATH`, so it is the version the system uses;
- installs a man page and bash, zsh and fish completions;
- sets `description`, `homepage`, `license`, `mainProgram`, `maintainers` and
  `platforms` (the three above).

### Flake

`flake.nix` provides, for each platform:

- `packages.default`, calling `package.nix`;
- `devShells.default`, with the compiler, Meson, clang-tools and valgrind;
- `checks`, running the build and tests;
- `overlays.default`, adding `nixquery`;
- `nixosModules.default`, `homeModules.default` and `darwinModules.default`,
  described below.

Usage: `nix run github:OWNER/nixquery -- search ripgrep`.

### Updating after a rebuild

A Nix package cannot run anything when it is installed, so this needs a module. The
flake provides three, each with `programs.nixquery.enable` (installs the package)
and `programs.nixquery.autoUpdate` (on by default):

| Module | Hook |
|---|---|
| `nixosModules.default` | `system.userActivationScripts`, which NixOS runs for each logged-in user at every switch, and at login |
| `homeModules.default` | `home.activation`, after `linkGeneration` (Linux and macOS) |
| `darwinModules.default` | none: installs the package only; use the Home Manager module for the hook |

The NixOS and Home Manager hooks on Linux only start a systemd user service,
`nixquery-update.service`, without waiting for it, so a rebuild takes no longer and
cannot fail because of it. The service runs `n$ --if-needed` at low CPU and disk
priority as the user, never as root. On macOS the Home Manager hook starts the
command in the background. `--if-needed` exits at once if the index is up to date,
which makes the run at login cheap. Until the new index is ready, commands use the
old one.

For use without the flake, the NixOS module would be proposed to nixpkgs along with
the package.

### nixpkgs

`pkgs/by-name/ni/nixquery/package.nix` is the same file, with the source taken
from a tagged release through `fetchFromGitHub` and `versionCheckHook` added.
Before a pull request can be opened, the project needs:

- a public repository with a tagged release;
- a `LICENSE` file (MIT);
- a maintainer entry in nixpkgs;
- a build on each listed platform.

Acceptance is up to the nixpkgs reviewers, so the flake is the primary way to
install it. Publishing the repository and opening the pull request are the
owner's steps.

## Tests

- **Unit:** `store_path.c` (such as `python3.14-foo-1.2`, `gtk+3-3.24.52`,
  `jq-1.8.2-bin`, names without a version), search ranking, dotted and
  undotted words, typo distance, and pattern matching.
- **Commands:** run `n$` against a small index and a fake profile, with a stub
  `nix` on `PATH`. Compare the output, piped and on a terminal, and the exit
  codes. These need no network, so they also run inside the Nix build.
- **Update:** a failed step leaves the old index usable; a busy index is retried.
- **Settings:** saved, shown, restored with `default`, and unchanged after a bad
  value; every alias runs the same command as its new name.
- **Read-only:** running every command, including `n$` alone, adds no `.drv` file or
  package to the store and changes no profile.
- **Other systems:** GitHub Actions builds the flake and runs `n$`, `list`,
  `search`, `has` and `path` for real on Ubuntu (x86_64 and ARM) and macOS
  (Apple silicon). This needs the public repository.
- **By hand, before a release:** NixOS, and nix-darwin if a machine is available.

## Done when

- `n$ list` and `n$ list --manual` match the packages on the
  development machine, apart from the limits listed above.
- `n$ search`, `list` and `has` finish in under 0.3 s with an index present.
- `n$ search emacs` lists nothing merely for being in `emacsPackages`, and
  `n$ search emacspakages.ben` finds `emacsPackages.benchstat`.
- `"$(n$ path firefox)/bin/firefox"` starts the installed Firefox.
- `n$ has rg` and `n$ has firefox` give the right packages, and `n$ has` fails
  clearly for a command that is not installed.
- After a rebuild with the module enabled, the index updates by itself.
- `nix flake check` passes on every platform in the table above.
