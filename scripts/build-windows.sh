#!/usr/bin/env bash
set -euo pipefail

# Build sit2chd.exe from the bundled C sources.
# Run from the repository root in an MSYS2 UCRT64 shell.

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
mkdir -p dist

gcc -O2 -s -DHAVE_CONFIG_H -Isource -municode -static \
  -o dist/sit2chd.exe \
  source/sit2chd.c \
  source/block.c \
  source/btree.c \
  source/data.c \
  source/file.c \
  source/hfs.c \
  source/low.c \
  source/medium.c \
  source/node.c \
  source/record.c \
  source/volume.c \
  source/version.c \
  source/os_win.c

printf '\nBuild successful: %s\n' "$ROOT/dist/sit2chd.exe"
