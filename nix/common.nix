rec {
  # The value, or the fallback if evaluating it fails.
  try = fallback: value:
    let r = builtins.tryEval (builtins.deepSeq value value);
    in if r.success then r.value else fallback;
  isPackage = v: try false (builtins.isAttrs v && (v.type or "") == "derivation");
  oneLine = builtins.replaceStrings [ "\t" "\n" "\r" ] [ " " " " " " ];
  row = fields: builtins.concatStringsSep "\t" (map (f: oneLine (toString f)) fields) + "\n";
  plain = builtins.unsafeDiscardStringContext;
  outputPaths = p: try [ ] (map (o: plain p.${o}.outPath) (p.outputs or [ "out" ]));

  # For the progress bar: how many steps there are, and that the one making this string is done.
  steps = count: builtins.trace "nixquery steps ${toString count}";
  step = string: builtins.seq string (builtins.trace "nixquery step" string);
}
