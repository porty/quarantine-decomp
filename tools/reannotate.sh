#!/bin/sh
# Regenerate out/obj1_annot.asm from out/obj1.asm using all tools/names*.txt
cd "$(dirname "$0")/../out" && python3 -I ../tools/annotate.py obj1.asm le > obj1_annot.asm
