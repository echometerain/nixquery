# bash completion for n$

_nixquery() {
  local current=${COMP_WORDS[COMP_CWORD]} previous=${COMP_WORDS[COMP_CWORD - 1]} words=
  COMPREPLY=()
  if ((COMP_CWORD == 1)); then
    words='list search info has deps used-by path config --help --version'
  else
    case ${COMP_WORDS[1]}:$previous in
      config:--flake | config:--nixpkgs)
        compopt -o filenames
        mapfile -t COMPREPLY < <(compgen -d -- "$current")
        return ;;
      path:--output) words='out bin dev lib man doc info' ;;
      search:--limit) return ;;
      list:*) words='--manual --deps --size --set --source' ;;
      search:*) words='--all --limit --update' ;;
      config:*) words='--flake --nixpkgs' ;;
      path:* | deps:* | used-by:*)
        if [[ $current == -* && ${COMP_WORDS[1]} == path ]]; then
          words=--output
        else
          words=$('n$' list 2>/dev/null | cut -f 1)
        fi ;;
    esac
  fi
  mapfile -t COMPREPLY < <(compgen -W "$words" -- "$current")
}

complete -F _nixquery 'n$' nqr
