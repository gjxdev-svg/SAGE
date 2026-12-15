#!/usr/bin/env bash
# Deletes the old build folders and builds SAGE (the editor) and the SAGE Hub from scratch on a Mac, then puts three things
# in <project>/dist and installs the two apps into /Applications:   "SAGE.app"   "SAGE Hub.app"   Sample/Emberfall
# Same layout the GitHub release has, so what you test here is what users get. Run it from anywhere:  ./Tools/rebuild-mac.sh
# It deletes only: build/  hub-build/  Hub/build/  dist/   (never your sources, and not Library/Tools, so Slang and .NET are not downloaded again)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
SLANG_VERSION="2026.22"
JOBS="$(sysctl -n hw.ncpu)"

say()  { printf '\n\033[1;36m== %s\033[0m\n' "$*"; }
die()  { printf '\n\033[1;31mERROR: %s\033[0m\n' "$*" >&2; exit 1; }

# ---- 1. what the Mac needs ---------------------------------------------------------------------------------------------
say "Checking tools"
[ "$(uname -s)" = "Darwin" ] || die "This script is for a Mac."
xcode-select -p >/dev/null 2>&1 || die "Install Apple's developer tools first:  xcode-select --install   (then run this again)"
command -v cmake >/dev/null 2>&1 || die "CMake is missing. Install it with:  brew install cmake   (Homebrew: https://brew.sh)"
command -v curl  >/dev/null 2>&1 || die "curl is missing."
if ! xcrun -sdk macosx metal --version >/dev/null 2>&1; then   # --version really runs the compiler: -f only finds a stub that fails later
  echo "The Metal shader compiler is missing; asking Xcode for it (needs the full Xcode app from the App Store) ..."
  xcodebuild -downloadComponent MetalToolchain || die "Install Xcode from the App Store, open it once, then run:  xcodebuild -downloadComponent MetalToolchain"
  xcrun -sdk macosx metal --version >/dev/null 2>&1 || die "Metal compiler still not found. Open Xcode once and accept the license, then run this again."
fi

# ---- 2. Slang (shader compiler), downloaded once into Library/Tools ------------------------------------------------------
if ! ls Library/Tools/slang*/bin/slangc >/dev/null 2>&1; then
  say "Downloading Slang $SLANG_VERSION"
  mkdir -p Library/Tools/slang
  curl -L --fail -o /tmp/slang-sage.tar.gz \
    "https://github.com/shader-slang/slang/releases/download/v${SLANG_VERSION}/slang-${SLANG_VERSION}-macos-aarch64.tar.gz"
  tar -xzf /tmp/slang-sage.tar.gz -C Library/Tools/slang
  chmod +x Library/Tools/slang/bin/slangc
  rm -f /tmp/slang-sage.tar.gz
fi

# ---- 3. delete the old build ----------------------------------------------------------------------------------------------
say "Deleting the old build"
rm -rf build hub-build Hub/build dist

# ---- 4. the editor ----------------------------------------------------------------------------------------------------------
say "Configuring the editor (first run downloads SDL3 and the .NET SDK, a few minutes)"
cmake -S Editor -B build -DCMAKE_BUILD_TYPE=Release -DSAGE_BUNDLE_DOTNET_SDK=ON

say "Building the editor, the player and the shaders"
cmake --build build --parallel "$JOBS"

say "Unit tests"
ctest --test-dir build --output-on-failure || echo "WARNING: some unit tests failed (the app is still built); scroll up to see which."

say "Making SAGE.app"
cmake --build build --target SageMacApp

# ---- 5. the Hub --------------------------------------------------------------------------------------------------------------
say "Configuring and building the Hub"
cmake -S Hub -B hub-build -DCMAKE_BUILD_TYPE=Release
cmake --build hub-build --parallel "$JOBS" --target SageHubApp

# ---- 6. put everything in dist/ (same as the GitHub release) -----------------------------------------------------------
say "Assembling dist/"
mkdir -p dist/Sample
APP="dist/SAGE.app"
cp -R build/SAGE.app "$APP"
R="$APP/Contents/Resources"

# what the editor needs next to itself (the CI does exactly this)
cp -R build/Shaders "$R/Shaders"
[ -d Assets ]       && { rm -rf "$R/Assets";  cp -R Assets "$R/Assets"; }
[ -d build/Icons ]  && { rm -rf "$R/Icons";   cp -R build/Icons "$R/Icons"; }
[ -d build/dotnet ] && { rm -rf "$R/dotnet";  cp -R build/dotnet "$R/dotnet"; }
if [ -d build/Scripts ]; then
  rm -rf "$R/Scripts"; cp -R build/Scripts "$R/Scripts"
  cp Scripts/Sage.Controls.targets "$R/Scripts/"
fi
rm -rf "$R/ScriptCoreSource"; mkdir -p "$R/ScriptCoreSource"
cp -R Scripts/SageScriptCore/. "$R/ScriptCoreSource/"
rm -rf "$R/ScriptCoreSource/obj" "$R/ScriptCoreSource/bin"
[ -d build/PlayerKit ] && { rm -rf "$R/PlayerKit"; cp -R build/PlayerKit "$R/PlayerKit"; }   # File > Build Game: this Mac's kit
# the kits of the other systems can only be built by GitHub; Tools/harvest-kits.sh keeps them in Library/PlayerKits
mkdir -p "$R/PlayerKit"
if ls Library/PlayerKits/*/kit.json >/dev/null 2>&1; then
  for k in Library/PlayerKits/*/; do
    id="$(basename "$k")"
    [ -d "$R/PlayerKit/$id" ] || ditto "$k" "$R/PlayerKit/$id"
  done
else
  echo
  echo "NOTE: no Windows/Linux player kits yet. Get them once from a release download:"
  echo "      ./Tools/harvest-kits.sh ~/Downloads/SAGE-macOS      (the unzipped release folder)"
  echo
fi
echo "Player kits in the editor:"; ls "$R/PlayerKit"
codesign --force --deep --sign - "$APP" || echo "WARNING: could not sign the editor app"

cp -R "hub-build/SAGE Hub.app" "dist/SAGE Hub.app"
rm -rf "dist/SAGE Hub.app/Contents/Resources/Samples"      # the Hub app would otherwise carry every sample in the repo
codesign --force --deep --sign - "dist/SAGE Hub.app" || echo "WARNING: could not sign the Hub app"

# the sample game: Emberfall only, without anything a machine wrote
cp -R Samples/Emberfall dist/Sample/Emberfall
rm -rf dist/Sample/Emberfall/Library dist/Sample/Emberfall/Tests dist/Sample/Emberfall/Tools \
       dist/Sample/Emberfall/Scripts/obj dist/Sample/Emberfall/Scripts/bin \
       dist/Sample/Emberfall/Scripts/Sage.user.props dist/Sample/Emberfall/global.json
find dist/Sample -name '.DS_Store' -delete

# ---- 7. install into Applications: exactly one SAGE and one SAGE Hub, any older SAGE apps are removed ----------------------------------
say "Installing into /Applications"
for old in "SAGE Editor.app" "SAGE.app" "SAGE Hub.app"; do
  rm -rf "/Applications/$old" "$HOME/Applications/$old"
done
for name in "SAGE.app" "SAGE Hub.app"; do
  ditto "dist/$name" "/Applications/$name"
done

say "Done"
echo "  /Applications/SAGE Hub.app"
echo "  /Applications/SAGE.app"
echo "  $ROOT/dist/Sample/Emberfall   (the sample game)"
echo
echo "Open the Hub. If it says no editor is installed: Installs > Locate > pick /Applications/SAGE.app."
echo "First launch of an unsigned app: right-click > Open."
open /Applications
