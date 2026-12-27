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
  # Those of the outputs that a profile would get.
  installedPaths = p: try [ ] (map plain (if p.outputSpecified or false then [ p.outPath ]
    else map (o: p.${o}.outPath) (p.meta.outputsToInstall or [ "out" ])));

  # For the progress bar: how many steps there are, and that the one making this string is done.
  steps = count: builtins.trace "nixquery steps ${toString count}";
  step = string: builtins.seq string (builtins.trace "nixquery step" string);
}
