#!/usr/bin/env bash
# Installs the .NET 11 SDK (includes the runtime) into <repo>/Library/Tools/dotnet.
# Put this file in the repo root (next to global.json) and run:  bash setup-dotnet.sh
# CMake does the same thing on configure; this script just lets you do it first, by hand.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
INSTALL_DIR="$ROOT/Library/Tools/dotnet"
CHANNEL="${1:-11.0}"

mkdir -p "$INSTALL_DIR"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "Downloading dotnet-install.sh ..."
curl -fsSL https://dot.net/v1/dotnet-install.sh -o "$TMP/dotnet-install.sh"

echo "Installing .NET SDK channel $CHANNEL into $INSTALL_DIR ..."
bash "$TMP/dotnet-install.sh" --channel "$CHANNEL" --install-dir "$INSTALL_DIR" --no-path

echo
echo "Installed SDK version:"
"$INSTALL_DIR/dotnet" --version

if [ ! -f "$ROOT/global.json" ]; then
  echo
  echo "WARNING: $ROOT/global.json is missing. Copy it to the repo root so VS Code uses this SDK."
fi

echo
echo "Done. Now reload VS Code (Cmd+Shift+P > Developer: Reload Window)."
