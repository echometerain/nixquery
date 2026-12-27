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

if host_machine.system() == 'darwin'
  # Without it macOS hides what is not in POSIX, such as getting the terminal's width.
  add_project_arguments('-D_DARWIN_C_SOURCE', language: 'c')
endif

deps = [
  cc.find_library('leveldb', has_headers: 'leveldb/c.h'),
  dependency('libcjson'),
]

lib = static_library('nixquery',
  'src/str.c',
  'src/store_path.c',
  'src/db.c',
  'src/match.c',
  'src/run.c',
  'src/ui.c',
  'src/config.c',
  'src/index.c',
  'src/profiles.c',
  'src/update.c',
  'src/commands.c',
  dependencies: deps)

n = executable('n$', 'src/main.c', link_with: lib, dependencies: deps, install: true)

foreach name : ['store_path', 'db', 'match', 'run', 'ui', 'config', 'profiles', 'update']
  test(name, executable('test_' + name, 'tests/test_' + name + '.c',
    include_directories: 'src', link_with: lib, dependencies: deps),
    env: {'TEST_DIR': meson.current_source_dir() / 'tests'})
endforeach

install_data('nix/common.nix', 'nix/set.nix', 'nix/paths.nix', 'nix/system.nix', 'nix/info.nix',
  install_dir: nix_dir)

test('commands', files('tests/commands.sh'),
  args: [n, executable('set_key', 'tests/set_key.c', include_directories: 'src', link_with: lib, dependencies: deps)],
  env: {'TEST_DIR': meson.current_source_dir() / 'tests'},
  timeout: 120)

install_man('man/n$.1')
datadir = get_option('datadir')
install_data('completions/n$.bash', rename: 'n$', install_dir: datadir / 'bash-completion' / 'completions')
install_data('completions/_n$', install_dir: datadir / 'zsh' / 'site-functions')
install_data('completions/n$.fish', install_dir: datadir / 'fish' / 'vendor_completions.d')
