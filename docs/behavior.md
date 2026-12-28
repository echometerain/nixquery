# How n$ behaves

Details that can matter when a result surprises you. `man 'n$'` describes the commands and
options; this file describes how `n$` decides what to show.

## Which packages count as installed

A package is installed if it is in one of these profiles. They are read in this order, and those
that do not exist are skipped:

1. `/run/current-system/sw` (NixOS, nix-darwin)
2. `/etc/profiles/per-user/$USER` (NixOS, nix-darwin)
3. `~/.nix-profile`
4. `~/.local/state/nix/profile`
5. `/nix/var/nix/profiles/default`

- Home Manager's packages are found inside whichever of these contains them.
- Dependencies are not installed packages. They are in the store, where the packages that need them
  find them, but not in a profile, so you cannot run their commands. `n$ list --deps` adds them.
  `n$` calls them non-profile dependencies.
- In `deps` and `deps-on`, `[in profile]` marks packages that are installed themselves. The others
  are only there because something needs them, or not at all if you ask about a package that is not
  installed.
- Files that a NixOS or Home Manager module generates, such as `autostart-ibus-daemon`, are listed
  too. They often have no version or package set.
- Packages from apt, dnf or Homebrew are not shown.

### Installed, in a profile, manually installed, hidden

These answer different questions, so a package can be several of them at once:

| Term | Question | Shown by |
|---|---|---|
| In a profile | Is it installed, or only in the store because something needs it? | `[in profile]` in `deps` and `deps-on` |
| Manually installed | Who asked for it: you, or a module? | `*` in `list` |
| Hidden | Are its files used, or those of another package? | `hidden` in `list`, `has` and `info` |

| Example | In a profile | Manually installed | Hidden |
|---|---|---|---|
| `ripgrep`, which you added to your configuration | yes | yes | no |
| `procps`, which NixOS adds; other packages provide its `kill` and `uptime` | yes | no | partly: `kill` and `uptime` |
| `hostname-hostname-debian`, which NixOS adds; `hostname` comes from `net-tools` | no | no | completely |
| gcc's libraries, which `ripgrep` needs | no | no | no: only a dependency |

A completely hidden package is in your configuration but not in a profile, because a profile only
refers to packages whose files it uses. `list` shows it anyway. If you add a package yourself and it
ends up completely hidden, it is both manually installed and hidden.

### Names and versions

Names and versions come from the store path. The version starts at the first `-` that is followed
by a digit. The outputs of one package (`jq-1.8.2-bin`, `jq-1.8.2-man`) are shown as one.

Outputs with unusual names, such as `su` in `shadow-4.20.4-su`, are recognised by the derivation that
Nix has noted down for the store path. An ending that is not an output stays in the version:
`libreoffice 26.8.3.1-wrapped`. For packages that are not in the store, `deps` knows only the usual
output names, so there `gcc 16.2.0-libgcc` can appear.

`info`, `deps` and `deps-on` show which outputs are meant, unless it is only the main one:
`gcc 16.2.0 (lib)` is gcc's libraries, not the compiler. In `openssl 3.5.1 (bin, out)`, `out` is
the main output. In `deps-on` these are the outputs that need the package.

## Manually installed packages

| Package | Mark |
|---|---|
| Added by your own configuration files | manual |
| Added by a module of NixOS, nix-darwin or Home Manager | automatic |
| Brought into the profile by another package | automatic, unless you added it too |
| Installed with `nix profile` or `nix-env` | manual |
| In the default profile only | automatic |

- A program enabled with an option (`programs.git.enable = true`) is automatic, because a module
  adds the package.
- Packages are compared by name and version, or by name alone if the configuration has changed
  since the last rebuild.
- If the configuration cannot be read, or is not a flake, system and Home Manager packages have no
  mark.

## Marks in `list`

| On a terminal | When piped | Meaning |
|---|---|---|
| `*` | `manual` | manually installed |
| nothing | `auto` | installed by a module or another package |
| `~` | `dep` | non-profile dependency, only with `--deps` |
| nothing | empty | installed, but it is not known by whom |

## Hidden packages

If two installed packages have the same file, only one of them is used. The other is hidden.

| Hidden | `list` | `has` | `info` |
|---|---|---|---|
| Some of its files | shown as usual | file marked `hidden` | `hidden binaries`, `hidden desktop entries` |
| All its commands and desktop entries, and no profile refers to it | marked `hidden` | file marked `hidden` | the same |

About packages marked `hidden` in `list`:

- They are found by comparing your configuration with the profiles, so only for system and Home
  Manager packages, and only after `n$ list` has run once.
- Packages without commands or desktop entries, such as fonts, are left out if no profile refers
  to them. `n$` cannot tell whether they are hidden or simply not linked.
- Nothing protects them from garbage collection. Once deleted, they are no longer shown.

`has` uses the first profile that has the file, in the order of your `PATH`, then in the order
above.

## Which package `path` chooses

`n$ path NAME` accepts an attribute name or the name shown by `n$ list`, exactly as written. If
several installed packages match, the first difference in this list decides:

1. A package that is not marked `hidden` in `list`.
2. A package whose attribute is exactly NAME.
3. A manually installed package.
4. The first profile, in the order above.
5. The first store path alphabetically, which starts with the hash and so is arbitrary.

The path goes to stdout; a note on stderr names the others. `deps` and `deps-on` choose in the same
way, without a note.

If nothing matches, `n$` asks Nix, because the store can have another name: `python3.14-requests`
for `python3Packages.requests`. This can take up to a second, and finds only the version in nixpkgs.

Of a package with several outputs, `path` prints the one that contains `bin`, else the main one.
`--output NAME` selects another.

Step 2 needs the package list, which `n$ search` makes. Step 3 needs `n$ list` to have run once,
except for `nix profile` packages.

## Attributes of installed packages

The package list has no store paths, so an installed package gets the attribute that fits best:

1. For a flake input's package, the one with the same store path.
2. The one with its name in its package set, if `n$ list` shows a set: `kdePackages.ark`, not the
   unrelated `ark`.
3. The attribute that equals its name, if the version is the same.
4. One with the same name and version: `gnome-tecla` for `tecla 51.0`, not the unrelated `tecla 1.6.3`.
5. The attribute that equals its name, whatever the version.
6. One with the same name.

Packages for an interpreter have its version in their store name, such as `python3.14-requests` or
`perl5.42.3-URI`. They are matched to the set for that interpreter: `python314Packages.requests`,
not `python313Packages.requests`, or to the top level if `n$ list` shows `pkgs`
(`python3.14-auto-cpufreq` is `auto-cpufreq`). The package's own version must be the same too. A set without a
version, such as `perlPackages` or `rubyPackages`, is taken to be for the interpreter you have.

Longer store names, such as `killall-psmisc` and `rustc-wrapper`, are matched to `killall` and `rustc`
if the version is the same.

If several fit equally well, the shortest is used, then the first alphabetically. The `[installed]`
mark in `search` depends on this, so it can be on another attribute than the one you installed. For
example, `perlPackages.URI` gets the mark, but `perl5Packages.URI`, the same package, does not.

## Package set and source in `list`

- **Source** is the flake input, or `system`, `home-manager`, `profile` or `default` for packages
  from nixpkgs or of unknown origin.
- **Set** is where the package's name leads to that same package: `pkgs` for the top level, else
  one of about 20 common sets such as `kdePackages`.
- Wrappers are also looked up under shorter names: `gcc-wrapper` as `gcc` or `gcc14`.
- The set stays empty if the attribute is named differently (`texinfo-interactive` is
  `texinfoInteractive`), and for packages from other flake inputs.
- **Size** is that of the package's own installed outputs, without its dependencies. For a
  wrapper, such as `firefox` or `libreoffice`, it includes the unwrapped package, unless that is
  installed itself. `list --deps` also has the unwrapped package in a row of its own.

## Dependencies in `info`

- **`installed`** is `no, non-profile dependency` if this version is in the store only because
  installed packages need it.
- **`non-profile versions`** are all versions in the store that installed packages need but that are
  not in a profile themselves.
- **`dependents`** lists what needs the installed version, or else the version that `info` shows. If
  the package is not installed, `n$ deps-on` covers all its versions instead.
- **The name** can also be one that `n$ list` shows. If it is not an attribute, `info` shows the
  attribute found as described above: `kdePackages.kate` for `kate`. Without one, as for
  `nixos-help`, only what is known about the installed package is shown.
- **Other installed versions** are `version in use` if one provides this package's files instead,
  `hidden version` if another package provides some of theirs, else `other version`.
- **`installed version`** is shown if it differs from the version in nixpkgs. A longer version in the
  store name (`glibc-2.44-79` for 2.44) is not a difference.
- **`depends on`** is what the installed package needs to run, found by looking at which store paths
  its files refer to. **`with dependencies`** counts these, what they need in turn, and the package
  itself.
- **`build dependencies`** are the packages that nixpkgs declares for building it. They are usually
  not on your system. The standard compiler and tools are not declared, so they are missing, and
  setup scripts are left out. They belong to the version that `info` shows, not to the installed one
  if that differs.
- A package can be in both, such as a library that is linked to.

`deps` for a package that is not installed asks about the outputs that would be installed, so not
about what only its `dev` or `debug` output needs.

## Search

Every word must match. Case is ignored.

| Word | Matches |
|---|---|
| `emacs` | names and descriptions at the top level; only the package's own name inside a set |
| `emacsPackages.ben` | names in that set |
| `emacsPackages.` | the whole set |
| `zen-browser#` | everything from that flake input |
| `python3*` | whole names only, not descriptions |

**Order:** exact name, name that starts with the word, name that contains it, description. With
several words, the worst match counts. Then the top level comes before sets, then the package whose
attribute is the word (`util-linux` before `eject`, which has the same name in the store), then those
whose attribute starts with it, then alphabetical order.

**Suggestions** in `info` and `deps` for an unknown name follow the typo rule below, and include
packages with exactly this name in a set: `kdePackages.breeze` for `breeze`.

**Typos** are corrected only if nothing matches: one edit for words of 4 to 7 letters, two for
longer words, none for shorter ones. Swapping two neighbouring letters is one edit. Names in sets are
compared only if nothing at the top level is similar. Words with `*` or `?` are not corrected.

**Flake inputs:** a package that is only called `default` is also found by its pname:
`clipboard-sync#default` by `clipboard-sync`.

**Quotes:** attributes are shown and accepted without the quotes that Nix needs in
`emacsPackages."0x0"`. `info` accepts them with quotes too.

**Duplicates:** the same name and version in several sets is shown once, with the attribute of the
installed one, else the shortest, unless a word contains `.` or `#`.

**Limit:** 20 results on a terminal, all when piped.

**Published list:** on NixOS the list was made on x86_64 Linux. It has `python314Packages` but not
the aliases `python3Packages`, `luaPackages` and `coqPackages`. `n$ info` knows the aliases.

## When data is updated

| Data | Updated |
|---|---|
| Installed packages | by `n$ list`, when a profile has changed |
| Package list, on NixOS | by `n$ search`, when the system's nixpkgs has changed |
| Package list, elsewhere or with a custom nixpkgs | only by `n$ search --update` |
| Packages of flake inputs | by `n$ search`, when `flake.lock` has changed |

- After a rebuild, `n$ list` reads the configuration again, which takes a few seconds. After
  `nix profile` or `nix-env` it only reads the profiles.
- Other commands always see the current profiles, but marks, sources and hidden packages can be out
  of date until `n$ list` runs. The NixOS and Home Manager modules run it after each rebuild.
- If you change the configuration without rebuilding, `n$ list` does not notice.
- Files in `~/.cache/nixquery` can be deleted at any time, and another version of `n$` does not use
  them. They are made again as in the table, so outside NixOS or with a custom nixpkgs, run
  `n$ search --update`.

## Network and store

- `n$` needs Nix 2.28 or newer. Nix 2.25 and older cannot run its expressions. Nix 2.26 can, but takes
  `nixpkgs` to be the latest unstable instead of your system's, so `info` shows other versions.
- `search` downloads the package list on NixOS, and `deps` asks cache.nixos.org about packages that
  are not installed.
- `n$` never installs or builds anything. If Nix does not have the source of nixpkgs or of a flake
  input yet, Nix downloads it to the store.

## Output

- On a terminal, columns are aligned and descriptions are cut to the window width.
- When piped, fields are separated by tabs and nothing is cut or left out. New columns are only
  ever added at the end.
- Exit codes: 0 found, 1 nothing found, 2 error.
