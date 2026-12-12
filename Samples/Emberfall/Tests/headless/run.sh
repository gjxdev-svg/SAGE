#!/bin/sh
# Plays the real Emberfall scripts on the real SageScriptCore runtime with a fake engine (no window, no GPU),
# beats all three stages and clicks every button on the "Level beat!" screen.
# Needs a .NET SDK 10 or newer. Usage: Tests/headless/run.sh [path/to/Scripts/SageScriptCore]
set -e
HERE=$(cd "$(dirname "$0")" && pwd); GAME=$(cd "$HERE/../.." && pwd)
CORE=$(cd "${1:-$GAME/../../Scripts/SageScriptCore}" 2>/dev/null && pwd || true)
[ -d "$CORE" ] || { echo "SageScriptCore not found at $CORE (pass the path as the first argument)"; exit 2; }
OUT=${TMPDIR:-/tmp}/emberfall-headless; rm -rf "$OUT"; mkdir -p "$OUT/game" "$OUT/run"
cp -R "$CORE" "$OUT/core"; rm -rf "$OUT/core/bin" "$OUT/core/obj"; sed -i.bak 's/net11.0/net10.0/' "$OUT/core/SageScriptCore.csproj"
cp "$GAME/Scripts/controls.input" "$OUT/game/controls.input"   # the engine's targets file turns it into the Actions class
cd "$OUT"   # leave the project folder: its global.json pins the editor's own SDK
dotnet build -c Release core/SageScriptCore.csproj >/dev/null
cat > game/GameScripts.csproj <<XML
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup><TargetFramework>net10.0</TargetFramework><LangVersion>latest</LangVersion><Nullable>enable</Nullable><ImplicitUsings>enable</ImplicitUsings><EnableDefaultCompileItems>false</EnableDefaultCompileItems></PropertyGroup>
  <ItemGroup><Compile Include="$GAME/Scripts/*.cs" /><Reference Include="SageScriptCore"><HintPath>$OUT/core/bin/Release/net10.0/SageScriptCore.dll</HintPath></Reference></ItemGroup>
  <ItemGroup><Using Include="Sage" /><Using Include="Sage.UI" /><Using Include="Sage.Api" Static="true" /><Using Include="System.Numerics" /></ItemGroup>
  <Import Project="$CORE/../Sage.Controls.targets" />
</Project>
XML
dotnet build -c Release game/GameScripts.csproj | grep -E "error|Build succeeded" || true
cp "$HERE/Program.cs" run/Program.cs; sed "s|\$(CoreDll)|$OUT/core/bin/Release/net10.0/SageScriptCore.dll|" "$HERE/Run.csproj.template" > run/Run.csproj
dotnet build -c Release run/Run.csproj >/dev/null
dotnet run --no-build -c Release --project run/Run.csproj -- "$OUT/game/bin/Release/net10.0/GameScripts.dll" "$GAME/Assets" "Emberfall"
