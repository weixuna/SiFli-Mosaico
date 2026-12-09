#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
POCKETJS_ROOT="${POCKETJS_ROOT:-$HOME/sf-pocketjs/pocketjs}"
SIFLI_SDK="${SIFLI_SDK:-$HOME/sf32/SiFli-SDK/v2.5.1}"
BOARD="${BOARD:-sf32lb57ey_mosaicox_n16r8-qspi}"
BUN="${BUN:-$HOME/.bun/bin/bun}"
CARGO="${CARGO:-$HOME/.cargo/bin/cargo}"
BUILD="$ROOT/build"
PROFILE="$BUILD/profile"
ARCHIVE="$BUILD/cargo/thumbv8m.main-none-eabihf/release/libpocket_sifli_runtime.a"

if [ ! -d "$POCKETJS_ROOT/node_modules" ]; then
  (cd "$POCKETJS_ROOT" && "$BUN" install --frozen-lockfile)
fi
ln -sfn "$POCKETJS_ROOT/node_modules" "$ROOT/node_modules"

"$BUN" "$POCKETJS_ROOT/tools/pocket.ts" host export \
  --config "$ROOT/pocket.host.config.ts" --out "$PROFILE"

POCKETJS_MINIFY="${POCKETJS_MINIFY:-1}" \
POCKETJS_QUICKJS_SOURCE="$ROOT/quickjs" \
"$BUN" "$POCKETJS_ROOT/tools/pocket.ts" compile \
  --config "$ROOT/pocket.host.config.ts" --output "$BUILD/app.pkb"

"$BUN" "$POCKETJS_ROOT/tools/build/sifli/epic.ts" \
  --bundle "$BUILD/app.pkb" --out "$BUILD/app.epic" \
  --ezip --ezip-bin "$SIFLI_SDK/tools/png2ezip/ezip_linux" --ezip-winsize 2048

CARGO_TARGET_DIR="$BUILD/cargo" "$CARGO" build --release --locked \
  --no-default-features --target thumbv8m.main-none-eabihf \
  --manifest-path "$POCKETJS_ROOT/programs/sifli/archive/Cargo.toml"

set +u
# shellcheck disable=SC1091
source "$SIFLI_SDK/export.sh"
set -u

export POCKETJS_ROOT
export POCKET_PROFILE_EXPORT_DIR="$PROFILE"
export POCKET_BUILD="$BUILD"
export POCKET_RUNTIME_ARCHIVE="$ARCHIVE"

cd "$ROOT/project"
scons --board="$BOARD" -j"$(nproc)"
