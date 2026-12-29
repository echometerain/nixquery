# nixquery: design

Status: approved 2026-12-26, revised the same day: LevelDB and the update command were
replaced by text files that update themselves.

`nixquery` is a small C program, run as `n$`, that answers the questions
`apt list`, `apt search` and `apt-cache` answer, for Nix.

**It is read-only.** It never installs, removes, builds or downloads packages, and
never changes a profile or configuration. The only files it writes are its own: three
text files in its cache, and its settings, written by `n$ config`.

## Goals

- List what is installed, and what was manually installed.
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

| Command | Purpose |
|---|---|
| `n$ list [PATTERN]` | List installed packages |
| `n$ list --manual` | Only manually installed packages |
| `n$ list --deps` | Include dependencies |
| `n$ search WORD...` | Search all available packages |
| `n$ info PACKAGE` | Show a package's details |
| `n$ has NAME` | Find the installed package with a command or desktop entry |
| `n$ deps PACKAGE` | What a package needs |
| `n$ deps-on PACKAGE` | What depends on a package |
| `n$ path PACKAGE` | Print an installed package's store path |
| `n$ config` | Show or change settings |

`n$` alone prints the same text as `--help`: every command with a short
description. An unknown command prints it too, and exits with 2.

### config

```
$ n$ config
flake     /etc/nixos        (default)
nixpkgs   nixpkgs           (default)

$ n$ config --flake ~/dotfiles
flake   /home/me/dotfiles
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
manually installed. On a terminal, manually installed packages are marked `*`; when piped, the
third column is `manual`, `auto` or, for dependencies, `dep`.
Outputs of one package (`jq-bin`, `jq-man`) are merged into one line. Outputs with unusual names
(`bind-9.20.31-host`) are recognised by the derivation that made them, which is looked at only for names
that may end with one.

```
$ n$ list
cowsay      3.8.4     *   51.2 KiB   pkgs   system
cups        2.4.20        8.9 MiB    pkgs   system
ripgrep     15.2.0    *   6.7 MiB    pkgs   system
```

The next columns are the size of the package itself (all its installed outputs, and the
unwrapped package if it is a wrapper, without what else it needs), its package set, and its source: a flake input other than nixpkgs, else `system`,
`home-manager`, `profile` or `default`. Set and source are empty if unknown, as for
dependencies. The last column is `hidden` for a completely hidden package.

**Hidden packages.** A profile refers to a package only if it has a link to one of its files. So
a package that loses all its files to others is in the configuration, but not in the profile.
`list` finds these by comparing the two. Such a package is shown as `hidden` if it has commands
or desktop entries and a profile has all of them, from other packages. Otherwise it is left out,
because it may have nothing that is linked, or not be there until the next rebuild.

| Option | Effect |
|---|---|
| `--size` | smallest first |
| `--set` | grouped by package set |
| `--source` | grouped by source |

They can be combined; with `--size` each group is sorted by size. On a terminal each group has
a heading with its number of packages and their total size. When piped there are no headings,
only the order changes.

`--deps` adds the dependencies, about 4,100 store paths on the development
machine, marked `~` on a terminal. PATTERN is a case-insensitive substring of the name, or a glob if it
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

`*` stands for any text and `?` for one character, as in `list`. A word with either must
match the whole name (`python3*`, `emacsPackages.ma*`), is not looked for in descriptions and
is not corrected for typos. Set names can have them too (`*Packages.requests`). Everything
else, such as `c++` or `[`, is literal.

Order: exact name, name starts with, name contains, description only. Within
each group, top-level packages come first, then one whose attribute is the word (others can have
the same pname, as `eject` has `util-linux`), then those whose attribute starts with it, then
alphabetical.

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
corrected. Swapping two neighbouring letters counts as one edit. Own names in sets are compared
only if nothing at the top level is similar. For a word with a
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

**Updating.** On NixOS the package list updates itself when the system's nixpkgs changes.
With a custom nixpkgs, or outside NixOS, only `n$ search --update` updates it, with or
without words to search for. Every search then ends with a reminder on stderr:

```
Package list last updated 12 days ago. To update it, run: n$ search --update
```

**Duplicates.** Several sets hold the same package (`python3Packages.requests`,
`python314Packages.requests`). Without a dot in the search, results with the same
own name and version are merged into the installed attribute, else the shortest.

### has

Finds which installed package provides a command or desktop entry. NAME is matched
exactly against command names, and against desktop entry file names with or without
`.desktop`. If nothing matches exactly, desktop entries containing NAME before `.desktop` are shown,
so `calculator` finds `org.gnome.Calculator.desktop`.

```
$ n$ has rg
ripgrep      15.2.0   bin/rg
```

Only files exposed to the user count: NAME must be in `bin` or `share/applications`
of a profile. That link leads to the package. Internal files, such as
`.firefox-wrapped`, are therefore not found, and neither are dependencies. The answer
is always current.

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

- PACKAGE must match exactly: an attribute name, or the name shown by `n$ list`. If neither is
  installed, Nix is asked for the package's name in the store, which can differ
  (`python3Packages.requests` is `python3.14-requests`).
  There is no typo matching and there are no suggestions.
- Only the path is written to stdout. If the package is not installed, nothing is
  written there, an error goes to stderr, and the exit code is 1.
- If several installed packages match, it prefers one that is not completely hidden, then an exact attribute name, then a
  manually installed package, then the first profile in the order below, then the first
  store path alphabetically. A note on stderr says which one was used and what the
  others were. Until `n$ list` has run once, which system and Home Manager packages were
  manually installed is not known, so that step only recognises `nix profile` ones.
- For a package split into outputs, it prints the one containing `bin`, else the
  main one. `--output man` selects another.
- It works without a package list, though then only names shown by `n$ list` are
  recognised.

It never downloads a missing package; `nix build --no-link --print-out-paths` does
that.

### info, deps, deps-on

`info` prints name, version, description, homepage, licence, main command, where
it comes from (nixpkgs or a flake input), whether it is installed, and manually,
and the installed version if it differs. It asks Nix directly (about 0.2 s), so
this data is not stored.

Meanwhile one `nix path-info --json --recursive` reads the references, size and deriver of everything
the profiles need. `dependents`, `depends on` and `with dependencies` are worked out from that, because
a `nix-store` for each question takes longer in all: `info firefox` took 0.5 s instead of 0.26 s. It asks for `--json-format 2`, as the
default layout may change. Nix before 2.33 and Lix refuse that option, so they are asked again without it, and
give the same data in layout 1, or in Lix's own. If the answer cannot be used, that is an error. A second `nix path-info` is needed
only for a hidden package that nothing in the profiles needs. `deps-on` works the same way.

An installed package is recognised by its attribute. Its store path is worked out only if an
installed package has the same name and version but another attribute (`utillinux` for
`util-linux`), because for a large package that takes over a second.

For an installed package it also prints:

| Field | Meaning |
|---|---|
| `binaries`, `desktop entries` | the files it exposes; `hidden binaries` and `hidden desktop entries` if another package's copy is used |
| `version in use`, `hidden version`, `other version` | other installed versions: one that provides the files instead, one with files that another package provides, or neither |
| `path` | the store path of each installed output |
| `size`, `with dependencies` | of its own outputs and what they wrap, and of everything it needs |
| `depends on` | as `deps` |

`build dependencies` are the packages that nixpkgs declares for building it (`nativeBuildInputs`,
`buildInputs` and the like), installed or not. Setup scripts, which have no version, are left out.
They belong to the version in nixpkgs, and do not count in `with dependencies`.

For a package that is not in a profile but that the profiles need in this version, `installed` is
`no, non-profile dependency`. `non-profile versions` lists every version that the profiles need
but that is not in a profile itself. `dependents` covers only the version shown, or the installed
one; `deps-on` covers all versions of a package that is not installed.

`dependents` is as `deps-on`, and is also shown for a package that is only a dependency. When
piped, a field with several values has one row for each. On a terminal they are joined, and only
the first 20 of `depends on` and `dependents` are shown.

`deps` lists direct runtime dependencies. For a package that is not
installed it asks the binary cache about the outputs that would be installed, which needs internet.

`deps-on` lists what depends directly on the package among everything the active
profiles need. The package asked about may be only a dependency (`n$ deps-on openssl`).
Paths used only by old system generations are left out.

In `deps` and `deps-on`, packages that are in a profile themselves are marked `[in profile]`, or
`profile` when piped. The others are there only because something needs them.

`info`, `deps` and `deps-on` name the outputs meant, unless it is only the main one:
`gcc 16.2.0 (lib)`, or `openssl 3.5.1 (bin, out)`. When piped, `deps` and `deps-on` have them in
the last column, separated by commas.

PACKAGE is an attribute name (`ripgrep`, `python3Packages.requests`), or the name of an installed
package as `list` shows it (`kate` for `kdePackages.kate`). An attribute comes first; if the installed
package of that name is another one, a hint on a terminal names its attribute. If it is
unknown, up to three similar names are suggested, using the typo rule above, or the same name in a
set (`kdePackages.breeze` for `breeze`). Quotes, as in `emacsPackages."0x0"`, are optional.

### Output rules

- On a terminal: aligned columns, colour, descriptions cut to the window width.
  Versions are dim in `list` and in the package lists of `info`.
  `NO_COLOR` is respected.
- When piped: one line per result, tab-separated, no colour, nothing cut and no
  hints. Columns are documented in the man page and only ever added at the end.
- Results go to stdout. Hints, warnings and progress go to stderr.
- Exit codes: 0 found, 1 nothing found, 2 error, also if the output cannot be written.
- Errors say what to do next: `no package list yet; run: n$ search --update`.

## How it works

### Files

Three text files in `${XDG_CACHE_HOME:-~/.cache}/nixquery`. The first line of each
names the nixquery version and commit that wrote it, then its key: what it was made from. A
file whose key no longer fits is made again. A file from another commit is deleted, because its
layout may differ; outside NixOS or with a custom nixpkgs, the package list must then be made
again with `n$ search --update`. The commit is set when building (`-Dcommit`); the flake uses the
source's hash if there are uncommitted changes.

| File | Key | Rows | Made by |
|---|---|---|---|
| `packages.tsv` | nixpkgs setting, revision | available packages: attribute, pname, version, description | `search` |
| `inputs.tsv` | configuration flake, hash of its `flake.lock` | packages of flake inputs, and their store paths | `search` |
| `installed.tsv` | configuration flake, resolved profiles | installed packages: origin, mark, flake input, package set, size, pname, version, hidden, store paths; what is manually installed; and the store paths of packages that are not in a profile | `list`, also after a rebuild |

The installed list is separate from the package list: `list` and `has` read only the first,
so a download never changes what they print. `search`, `info`, `path`, `deps` and `deps-on`
compare the two to find attributes.

LevelDB was used first and removed: `search` reads every package anyway, 150,000 lines take
about 40 ms, and without locks any number of commands can run at once. Files are written
next to the old one and renamed, so an interrupted update leaves the old one.

### The package list

NixOS publishes the packages of each release as `packages.json.br` (10 MB, about 420 MB of
JSON). `/run/current-system/nixos-version` names the nixpkgs revision of the running system.
If the list is from another revision:

1. Find the release with this revision in the listing of `releases.nixos.org`: the stable,
   unstable, small and nixpkgs folders, in that order.
2. Download its list, and read it one package at a time to save memory.

This takes about 1.6 s: 0.8 s to find and download the list, the rest to unpack and read it.
Splitting the download over 4 or 8 connections was no faster. If it fails, for example offline, the old list is used with a warning.
A revision that was never released has no list; `n$ search --update` then reads it from Nix.

With `n$ config --nixpkgs`, or outside NixOS, `n$ search --update` always reads the packages
from Nix: `nix search nixpkgs ^ --json` (2 s when Nix has it cached, else about 27 s) and one
evaluation for each set that it leaves out (6 s): `emacsPackages`, `rPackages`,
`python3Packages`, `luaPackages`, `coqPackages` and `beamPackages`.

Known limits of the published list: it is made on x86_64 Linux; and it has
`python314Packages` but not its alias `python3Packages` (nor `luaPackages` and
`coqPackages`), so a search for the alias shows the similar name. `n$ info` knows both.

### Attributes of installed packages

The published list has no store paths, so an installed package is matched by name: the
one with its pname in its package set (known from the configuration), else the attribute that is its
pname in the same version, else one with its pname and version, else the attribute that is its pname
in any version, else one with its pname; of several the shortest, then the first alphabetically. Packages of flake inputs are matched
by store path. For `python3.14-requests` the name is `requests`, in a set whose digits fit the
interpreter (`python314Packages`), and the version must be the same. Compared with asking Nix for the store paths (9 s), 488 of 521 paths got the
same attribute, and most others an equally good one (`util-linux`, not `utillinux`).

### Sources of installed packages

`installed.tsv` holds three things about where each package comes from: the origin (system,
Home Manager, the user's profile or the default profile), the flake input, and the package
set, such as `kdePackages`, or `pkgs` for the top level. Input and set are empty if unknown.

- **System and Home Manager:** `manual.nix` looks for the same name, defined in the same place,
  among the packages that the inputs offer; otherwise the input is the one whose source defines the package. The set is
  the one in which the package's pname leads to that package, out of a fixed list. For
  `tmuxPlugins` the prefix `tmuxplugin-` is removed first. If nothing is found, the name is
  shortened word by word, also with the major version added, so `gcc-wrapper` 14.4.0 is found as
  `gcc14` and `killall-psmisc` as `killall`. Packages that
  another package brings into the profile (`propagatedUserEnvPkgs`) are looked up too.
  Generated files have no set.
- **`nix profile`:** from the profile's `manifest.json`. `nix-env` does not note it down.

### Progress

When an index is made again, a line on stderr says so. On a terminal a bar follows, which is
erased at the end. It shows real progress: bytes downloaded and unpacked, packages reported by
`nix search -v`, and `builtins.trace` messages from our own expressions. Only the total for
`nix search` is an estimate, because Nix does not say it.

Reading which packages were manually installed shows the elapsed time instead of a bar:
`| Reading the configuration… 2 s`. Nearly all of that time is one evaluation of the
configuration, and Nix does not say how far it is.

### Profiles

Each one that exists is used, in this order. Duplicate targets are skipped.

| Profile | Found on | Manually installed? |
|---|---|---|
| `/run/current-system/sw` | NixOS, nix-darwin | see "Manual packages" |
| `/etc/profiles/per-user/$USER` | NixOS, nix-darwin | see "Manual packages" |
| `~/.nix-profile`, `~/.local/state/nix/profile` | everywhere | yes, except Home Manager's packages: see "Manual packages" |
| `/nix/var/nix/profiles/default` | everywhere | no |

The references of the resolved profile are its packages. They come from the same `nix path-info` as
for `info`. After a rebuild the profiles are read twice, before and after the configuration is evaluated,
but Nix is asked about them only once. Hidden packages that nothing in the profiles needs are asked about
together, with another `nix path-info`. `list --deps` uses one `nix path-info` too. A
reference named `home-manager-path` is a bundle, so it is replaced by its own
references. Generated entries such as `env-manifest.nix` are ignored.

### Staying read-only

Expressions run with `nix-instantiate --eval --raw`, which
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
  `deps-on`, wherever they came from, because those read the profiles.
- **Not installed:** `search` also lists what each input of the configuration
  flake offers under `packages.<system>`, so `search` and `info` find it. These are
  shown as `zen-browser#twilight`. Reading them took 6 s here, while the package list
  is downloaded, and is needed only when `flake.lock` changes.

An input's `default` package is left out if it is also listed under a proper name.
Inputs that only offer `legacyPackages`, such as a second copy of nixpkgs, are not
indexed: that would duplicate over 100,000 entries.

A search word without a `#` matches the package's own name or description, not
the input's name. If the own name is `default`, the pname counts too. Typing `zen-browser#` lists everything from that input.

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
from other inputs. A package matches by name and version or, if the configuration
has changed since the last rebuild, by pname. Store paths are not compared: working them out took
10 s instead of 3.5 s, and gave the same marks for all 403 packages. They are worked out only for
the few packages that are not in a profile, to tell which are hidden.

Measured on the development machine: 200 of 201 system packages matched an
installed path (11 s), and reading Home Manager's took 2 s. Everything Home Manager
installs there comes from its own modules, so all of it is `auto`.
`valueMeta` is a recent addition to nixpkgs; without it, Home Manager's packages
are listed without a mark, and the update says so.

If the configuration cannot be read, `list` warns, leaves out the
mark for system packages, and `list --manual` says why it
cannot answer for them.

### Keeping the installed list current

Reading which packages were manually installed, and where they come from, takes about 3.5 s, so its result is kept in
`installed.tsv`. `list` compares the active profiles with that file, whatever changed them:

| Change | What `list` does |
|---|---|
| none | reads the file (under 10 ms) |
| `nix-env`, `nix profile` | reads the profiles again (0.1 s) and keeps the marks |
| NixOS, nix-darwin or Home Manager | also reads the configuration again (3.5 s) |

Other commands never read the configuration; after a change they read the profiles.

So that nobody has to wait after a rebuild, the flake has two modules, each with
`programs.nixquery.enable`, which install the package and run `n$ list` afterwards:

| Module | Hook |
|---|---|
| `nixosModules.default` | `system.userActivationScripts`, for each logged-in user at every switch and at login. It starts the user service `nixquery-installed` without waiting, at low priority |
| `homeModules.default` | `home.activation`, in the background (Linux and macOS) |

A rebuild takes no longer and cannot fail because of them. There is no hook for nix-darwin
without Home Manager, or for `nix-env`, which cannot run anything afterwards; the next
`n$ list` updates the file there.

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

Nix must be 2.28 or newer: 2.25 has no `nix-instantiate --raw`, and in 2.26 `builtins.getFlake "nixpkgs"`
ignores the system's registry. Nix 2.27 was not tried.

Every command works on all of them. libcurl, Brotli and yyjson support them too. Only NixOS
on x86_64 has been tried so far; the others are covered by the tests below. Intel
Macs are left out because the nixpkgs release in use no longer supports them.

What differs, and where it is handled:

- **Profiles** (`profiles.c`): profiles that do not exist are skipped.
- **Package list:** published lists are used on NixOS only.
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

C11, warnings as errors in development, no global mutable state except the arena in `str.c`,
which holds strings, lists and small arrays until the program ends. Aim for about 1,000 lines, and
prefer clear code to clever code. The code is in `src`, and its headers are in `include`.

| File | Purpose |
|---|---|
| `main.c` | Argument parsing and the command table |
| `commands.c` | The commands `list`, `path`, `has` and `config` |
| `search.c` | The command `search`, and similar names |
| `info.c` | The commands `info`, `deps` and `deps-on` |
| `shared.c` | What all commands need: reading options, loading packages |
| `rows.c` | Merges and prints rows of name, version and mark |
| `providers.c` | Finds which package a command or desktop entry comes from |
| `update.c` | Decides when the files are out of date, and makes them |
| `remote.c` | Finds and downloads the published package list |
| `packages.c` | Reads the package list, and finds installed packages in it |
| `known.c` | Reads the file of installed packages |
| `cache.c` | Reads and writes the files and their keys |
| `profiles.c` | Finds profiles and reads what is installed |
| `closure.c` | Reads everything the profiles need, with one question to Nix |
| `store_path.c` | Splits store paths into pname, version and output |
| `match.c` | Search matching, typo distance and ranking |
| `config.c` | Reads and writes the settings file |
| `str.c` | String and list helpers |
| `files.c` | Reads folders, and replaces files in one step |
| `run.c` | Runs a program and returns its output |
| `ui.c` | Columns, colour, hints and errors |
| `nix/*.nix` | The Nix expressions for the update steps and `info` |

- `run.c` uses `fork` and `execvp` with an argument list. No shell is involved,
  so user input cannot be interpreted as commands.
- yyjson parses the published list and the output of `nix search`. Our own Nix
  expressions print tab-separated text instead.
- `nix/*.nix` files are installed to `share/nixquery` and found through a path
  set at compile time, so they can be read and tested by themselves.
- Tabs, newlines and other control characters in what comes from packages, and control characters in
  Nix's error messages, are replaced by spaces, so that a description cannot control the terminal.
- Every Nix command is passed
  `--extra-experimental-features "nix-command flakes"`.

Build system: Meson, for its built-in tests and pkg-config
support.

## Packaging

The package, attribute and repository are called `nixquery`; the command is
`n$`. Nix does not allow `$` in a store path name, but it is fine as a file name.
A test package confirmed that `nix build`, `nix run` and `nix shell` all work
with `meta.mainProgram = "n$"`, and that `n$` needs no quoting in bash, zsh or
sh. In fish it does, so the package also installs the symlink `nqr`. The attribute `nixquery` is currently unused in nixpkgs.

One `package.nix` serves both the flake and nixpkgs. It:

- depends on libcurl, Brotli and yyjson;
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
- `nixosModules.default` and `homeModules.default`, described above.

Usage: `nix run github:OWNER/nixquery -- search ripgrep`.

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
- **Commands:** run `n$` against a fake store, with a stub `nix` on `PATH` and published
  lists in a local folder. Compare the output, piped and on a terminal, and the exit
  codes. These need no network, so they also run inside the Nix build.
- **Update:** a failed update leaves the old file usable; damaged and missing published
  lists; when each file is made again.
- **Modules:** a virtual machine rebuilds, or switches Home Manager, and the hook runs as the user.
  Home Manager's test is not in `nix flake check`, so that the flake does not need Home Manager as an input.
- **Real Nix** (`real.sh`): the Nix expressions, which the stubs replace elsewhere, on the
  configuration in `tests/system`: which packages are manual and where they come from, flake inputs,
  extra sets, `info`, and the published list.
- **Settings:** saved, shown, restored with `default`, and unchanged after a bad
  value.
- **Read-only:** running every command, including `n$ search --update`, adds no `.drv` file or
  package to the store and changes no profile.
- **Other systems:** GitHub Actions builds the flake and runs `list`,
  `search`, `has` and `path` for real on Ubuntu (x86_64 and ARM) and macOS
  (Apple silicon), and `real.sh`; on Ubuntu also with the oldest supported Nix. macOS is a workflow of its own, as
  GitHub sometimes has no runner for it. A weekly run uses the newest nixpkgs, both stable and unstable.
- **Tried manually, before a release:** NixOS, and nix-darwin if a machine is available.

## Done when

- `n$ list` and `n$ list --manual` match the packages on the
  development machine, apart from the limits listed above.
- `n$ search`, `list` and `has` finish in under 0.3 s when their files are current.
- `n$ search emacs` lists nothing merely for being in `emacsPackages`, and
  `n$ search emacspakages.ben` finds `emacsPackages.benchstat`.
- `"$(n$ path firefox)/bin/firefox"` starts the installed Firefox.
- `n$ has rg` and `n$ has firefox` give the right packages, and `n$ has` fails
  clearly for a command that is not installed.
- `nix flake check` passes on every platform in the table above.
