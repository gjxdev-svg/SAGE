#!/usr/bin/env bash
# One-time: copies the Windows / Linux player kits out of a SAGE release download into Library/PlayerKits/ (kept, not in git).
# rebuild-mac.sh then puts them into your own SAGE.app, so your local build has every platform like the release does.
# Usage:  ./Tools/harvest-kits.sh <the unzipped SAGE-macOS folder, or the SAGE.app inside it>
#   e.g.  ./Tools/harvest-kits.sh ~/Downloads/SAGE-macOS
# Run it again with a newer release whenever the player code changes (the Windows/Linux players can only be built by GitHub).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="${1:-}"
[ -n "$SRC" ] && [ -e "$SRC" ] || { echo "Usage: $0 <unzipped SAGE-macOS folder or SAGE.app>"; exit 1; }

DEST="$ROOT/Library/PlayerKits"
mkdir -p "$DEST"
found=0
while IFS= read -r kits; do
  for kit in "$kits"/*/; do
    id="$(basename "$kit")"
    [ -f "$kit/kit.json" ] || continue
    [ "$id" = "macos-arm64" ] && continue          # this Mac's own kit is built locally
    rm -rf "$DEST/$id"
    ditto "$kit" "$DEST/$id"
    echo "kit: $id"
    found=$((found + 1))
  done
done < <(find "$SRC" -maxdepth 6 -type d -name PlayerKit -prune)
[ "$found" -gt 0 ] || { echo "No other player kits found under $SRC"; exit 1; }
echo "Done. Now run ./Tools/rebuild-mac.sh (or copy them yourself: the editor looks in <app>/Contents/Resources/PlayerKit)."
