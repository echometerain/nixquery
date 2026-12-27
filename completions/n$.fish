# fish completion for n$ and nqr

set -l all list search info has deps deps-on path config

for name in 'n$' nqr
    complete -c $name -f
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a list -d 'List installed packages'
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a search -d 'Search all available packages'
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a info -d "Show a package's details"
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a has -d 'Find what provides a command or desktop entry'
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a deps -d 'Show what a package needs'
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a deps-on -d 'Show the installed packages that need it'
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a path -d "Print an installed package's store path"
    complete -c $name -n "not __fish_seen_subcommand_from $all" -a config -d 'Show or change settings'
    complete -c $name -n "not __fish_seen_subcommand_from $all" -l help -d 'Show help'
    complete -c $name -n "not __fish_seen_subcommand_from $all" -l version -d 'Show the version'

    complete -c $name -n '__fish_seen_subcommand_from list' -l manual -d 'Only manually installed packages'
    complete -c $name -n '__fish_seen_subcommand_from list' -l deps -d 'Include dependencies'
    complete -c $name -n '__fish_seen_subcommand_from list' -l size -d 'Largest first'
    complete -c $name -n '__fish_seen_subcommand_from list' -l set -d 'Group by package set'
    complete -c $name -n '__fish_seen_subcommand_from list' -l source -d 'Group by source'
    complete -c $name -n '__fish_seen_subcommand_from search' -l all -d 'Show all results'
    complete -c $name -n '__fish_seen_subcommand_from search' -l update -d 'Update the package list first'
    complete -c $name -n '__fish_seen_subcommand_from search' -l limit -x -d 'Show at most N results'
    complete -c $name -n '__fish_seen_subcommand_from path' -l output -x -a 'out bin dev lib man doc info' -d 'Print this output'
    complete -c $name -n '__fish_seen_subcommand_from config' -l flake -r -d 'System configuration'
    complete -c $name -n '__fish_seen_subcommand_from config' -l nixpkgs -r -d 'The nixpkgs to search'
    complete -c $name -n '__fish_seen_subcommand_from path deps deps-on' -a "(nqr list 2>/dev/null | cut -f 1)"
end
