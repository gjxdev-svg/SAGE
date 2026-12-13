#!/usr/bin/env bash
# Packs a SAGE project into a folder that runs without the editor. Same layout as File > Build Game (Editor/Export/GameExporter.h):
#   <Name>/<Name>[.exe]   the release player
#   <Name>/...            engine runtime from the kit (Shaders, dotnet runtime, SageScriptCore.*, Assets/Fonts)
#   <Name>/Game/          project.sage, Assets/, GameScripts.dll, controls.input, scene_scripts.json
# Usage: package-game.sh <kitDir> <projectDir> <GameScripts.dll> <outDir> <Name> [exeSuffix, e.g. .exe]
set -euo pipefail
kit=$1; proj=$2; dll=$3; out=$4; name=$5; ext=${6:-}

[ -f "$kit/kit.json" ]            || { echo "no player kit in $kit"; exit 1; }
[ -f "$kit/SagePlayer$ext" ]      || { echo "$kit/SagePlayer$ext is missing"; exit 1; }
[ -f "$proj/project.sage" ]       || { echo "$proj/project.sage is missing"; exit 1; }
[ -d "$proj/Assets" ]             || { echo "$proj/Assets is missing"; exit 1; }
[ -f "$dll" ]                     || { echo "GameScripts.dll was not built: $dll"; exit 1; }

pkg="$out/$name"
rm -rf "$pkg"; mkdir -p "$pkg/Game"
cp "$kit/SagePlayer$ext" "$pkg/$name$ext"
for f in "$kit"/*; do
  case "$(basename "$f")" in SagePlayer|SagePlayer.exe|SagePlayerDev|SagePlayerDev.exe|kit.json) continue;; esac
  cp -R "$f" "$pkg/"
done
cp "$proj/project.sage" "$pkg/Game/project.sage"
cp -R "$proj/Assets" "$pkg/Game/Assets"
find "$pkg/Game/Assets" \( -name '.DS_Store' -o -name '*.tmp' \) -delete
[ -f "$proj/icon.png" ] && cp "$proj/icon.png" "$pkg/Game/icon.png"
cp "$dll" "$pkg/Game/GameScripts.dll"
[ -f "$proj/Scripts/controls.input" ]   && cp "$proj/Scripts/controls.input" "$pkg/Game/controls.input"
[ -f "$proj/scene_scripts.json" ]       && cp "$proj/scene_scripts.json"     "$pkg/Game/scene_scripts.json"
echo "SAGE export" > "$pkg/.sage-export"
echo "packed $pkg ($(find "$pkg" -type f | wc -l) files)"
