#!/bin/sh
# Imports out/le/image.bin into a Ghidra project (out/ghidra_proj), seeds
# functions/names/calling convention, analyses, and decompiles every game
# function to out/ghidra/*.c.  Needs Java 21 and Ghidra in $GHIDRA_HOME
# (default: ~/tools/ghidra_*).
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
GHIDRA_HOME=${GHIDRA_HOME:-$(ls -d "$HOME"/tools/ghidra_* | head -1)}
rm -rf "$ROOT/out/ghidra_proj" "$ROOT/out/ghidra"
mkdir -p "$ROOT/out/ghidra_proj"
"$GHIDRA_HOME/support/analyzeHeadless" "$ROOT/out/ghidra_proj" quarantine \
  -import "$ROOT/out/le/image.bin" \
  -loader BinaryLoader -loader-baseAddr 0x10000 \
  -processor x86:LE:32:default -cspec gcc \
  -scriptPath "$ROOT/tools/ghidra" \
  -preScript QuarSeed.java "$ROOT" \
  -postScript QuarDecompile.java "$ROOT/out/ghidra" \
  -max-cpu 8 2>&1 | grep -E "QuarSeed|QuarDecompile|ERROR|Exception" || true
