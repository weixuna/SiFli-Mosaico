#!/usr/bin/env bash
# Convert a PNG (or directory of PNGs) into SF32LB57-compatible .ezip (-winsize 2048).
# Usage:
#   ./tools/png2ezip.sh <input.png> [rgb565|rgb888] [outdir]
set -euo pipefail

if [ $# -lt 1 ]; then
  echo "Usage: $0 <input.png> [rgb565|rgb888] [outdir]" >&2
  exit 1
fi

SIFLI_SDK="${SIFLI_SDK:-$HOME/sf32/SiFli-SDK/v2.5.1}"
EZIP_BIN="${EZIP_BIN:-$SIFLI_SDK/tools/png2ezip/ezip_linux}"
INPUT="$1"
FMT="${2:-rgb565}"
OUTDIR="${3:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/disk}"

if [ ! -x "$EZIP_BIN" ]; then
  echo "ezip_linux not found at $EZIP_BIN" >&2
  exit 1
fi

mkdir -p "$OUTDIR"
"$EZIP_BIN" -convert "$INPUT" "-$FMT" -binfile 2 -binext .ezip -lvgl_version 8 -winsize 2048 -outdir "$OUTDIR"
