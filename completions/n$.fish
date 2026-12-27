# fish completion for n$

set -l all list search info has deps used-by path config

complete -c 'n$' -f
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a list -d 'List installed packages'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a search -d 'Search all available packages'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a info -d "Show a package's details"
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a has -d 'Find what provides a command or desktop entry'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a deps -d 'Show what a package needs'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a used-by -d 'Show the installed packages that need it'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a path -d "Print an installed package's store path"
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -a config -d 'Show or change settings'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -l if-needed -d 'Update the index only if it is out of date'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -l help -d 'Show help'
complete -c 'n$' -n "not __fish_seen_subcommand_from $all" -l version -d 'Show the version'

complete -c 'n$' -n '__fish_seen_subcommand_from list' -l manual -d 'Only packages chosen by hand'
complete -c 'n$' -n '__fish_seen_subcommand_from list' -l deps -d 'Include dependencies'
complete -c 'n$' -n '__fish_seen_subcommand_from search' -l all -d 'Show all results'
complete -c 'n$' -n '__fish_seen_subcommand_from search' -l limit -x -d 'Show at most N results'
complete -c 'n$' -n '__fish_seen_subcommand_from path' -l output -x -a 'out bin dev lib man doc info' -d 'Print this output'
complete -c 'n$' -n '__fish_seen_subcommand_from config' -l flake -r -d 'System configuration'
complete -c 'n$' -n '__fish_seen_subcommand_from config' -l nixpkgs -r -d 'The nixpkgs to search'
complete -c 'n$' -n '__fish_seen_subcommand_from path deps used-by' -a "('n\$' list 2>/dev/null | cut -f 1)"
