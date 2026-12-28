project('nixquery', 'c',
  version: '0.1.0',
  license: 'MIT',
  meson_version: '>=1.1',
  default_options: ['c_std=c11', 'warning_level=3', 'werror=true', 'buildtype=debugoptimized'])

cc = meson.get_compiler('c')
nix_dir = get_option('prefix') / get_option('datadir') / 'nixquery'
add_project_arguments(
  '-D_XOPEN_SOURCE=700', # POSIX 2008 with its XSI part, for realpath
  '-DNIXQUERY_VERSION="@0@"'.format(meson.project_version()),
  '-DNIXQUERY_NIX_DIR="@0@"'.format(nix_dir),
  language: 'c')
add_project_arguments('-Wshadow', '-Wconversion', '-Wmissing-prototypes', language: 'c')

if host_machine.system() == 'darwin'
  # Without it macOS hides what is not in POSIX, such as getting the terminal's width.
  add_project_arguments('-D_DARWIN_C_SOURCE', language: 'c')
endif

deps = [
  dependency('libbrotlidec'),
  dependency('libcurl'),
  dependency('yyjson'),
]

# Cached files from another commit are not used, as their layout may differ.
commit = get_option('commit')
commit_header = vcs_tag(
  command: commit != '' ? ['echo', commit] : ['git', 'describe', '--always', '--dirty', '--abbrev=40', '--exclude=*'],
  input: 'include/commit.h.in',
  output: 'commit.h',
  fallback: 'unknown')

headers = include_directories('include')
lib = static_library('nixquery',
  commit_header,
  'src/str.c',
  'src/files.c',
  'src/store_path.c',
  'src/closure.c',
  'src/match.c',
  'src/run.c',
  'src/ui.c',
  'src/config.c',
  'src/cache.c',
  'src/known.c',
  'src/packages.c',
  'src/remote.c',
  'src/profiles.c',
  'src/update.c',
  'src/rows.c',
  'src/providers.c',
  'src/shared.c',
  'src/search.c',
  'src/info.c',
  'src/commands.c',
  include_directories: headers, dependencies: deps)

n = executable('n$', 'src/main.c', include_directories: headers, link_with: lib, dependencies: deps,
  install: true)

encoder = dependency('libbrotlienc') # only for tests

foreach name : ['store_path', 'match', 'run', 'ui', 'config', 'profiles', 'packages', 'remote', 'damaged']
  test(name, executable('test_' + name, 'tests/test_' + name + '.c',
    include_directories: headers, link_with: lib, dependencies: [deps, encoder]),
    env: {'TEST_DIR': meson.current_source_dir() / 'tests'},
    timeout: 120)
endforeach

install_data('nix/common.nix', 'nix/set.nix', 'nix/inputs.nix', 'nix/manual.nix', 'nix/info.nix',
  install_dir: nix_dir)

test('commands', files('tests/commands.sh'),
  args: [n, executable('pack', 'tests/pack.c', dependencies: encoder)],
  env: {'TEST_DIR': meson.current_source_dir() / 'tests'},
  timeout: 120)

# meson test --setup valgrind: also finds the use of memory that was never set, which sanitizers do not.
add_test_setup('valgrind', exe_wrapper: find_program('tests/valgrind.sh'), timeout_multiplier: 5)

install_man('man/n$.1')
datadir = get_option('datadir')

# "nqr" is the same command, for fish, where $ needs quotes.
install_symlink('nqr', pointing_to: 'n$', install_dir: get_option('bindir'))
install_symlink('nqr.1', pointing_to: 'n$.1', install_dir: get_option('mandir') / 'man1')
install_symlink('nqr', pointing_to: 'n$', install_dir: datadir / 'bash-completion' / 'completions')
install_symlink('nqr.fish', pointing_to: 'n$.fish', install_dir: datadir / 'fish' / 'vendor_completions.d')

install_data('completions/n$.bash', rename: 'n$', install_dir: datadir / 'bash-completion' / 'completions')
install_data('completions/_n$', install_dir: datadir / 'zsh' / 'site-functions')
install_data('completions/n$.fish', install_dir: datadir / 'fish' / 'vendor_completions.d')
