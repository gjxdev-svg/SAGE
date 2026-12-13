#!/bin/sh
# Plays the real Emberfall scripts on the real SageScriptCore runtime with a fake engine (no window, no GPU),
# beats all three stages and clicks every button on the "Level beat!" screen.
# Needs a .NET SDK 10 or newer. Usage: Tests/headless/run.sh [path/to/Scripts/SageScriptCore]
set -e
HERE=$(cd "$(dirname "$0")" && pwd); GAME=$(cd "$HERE/../.." && pwd)
CORE=${1:-$GAME/../../Scripts/SageScriptCore}
[ -d "$CORE" ] || { echo "SageScriptCore not found at $CORE (pass the path as the first argument)"; exit 2; }
OUT=${TMPDIR:-/tmp}/emberfall-headless; rm -rf "$OUT"; mkdir -p "$OUT/game" "$OUT/run"
cp -r "$CORE" "$OUT/core"; rm -rf "$OUT/core/bin" "$OUT/core/obj"; sed -i.bak 's/net11.0/net10.0/' "$OUT/core/SageScriptCore.csproj"
ACT=$(find "$GAME/Scripts/obj" -name Actions.g.cs 2>/dev/null | head -1)
[ -n "$ACT" ] || { echo "Scripts/obj has no Actions.g.cs: open the project in the SAGE editor once so it compiles the scripts"; exit 2; }
cp "$ACT" "$OUT/game/Actions.g.cs"
cd "$OUT"   # leave the project folder: its global.json pins the editor's own SDK
dotnet build -c Release core/SageScriptCore.csproj >/dev/null
cat > game/GameScripts.csproj <<XML
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup><TargetFramework>net10.0</TargetFramework><LangVersion>latest</LangVersion><Nullable>enable</Nullable><ImplicitUsings>enable</ImplicitUsings><EnableDefaultCompileItems>false</EnableDefaultCompileItems></PropertyGroup>
  <ItemGroup><Compile Include="Actions.g.cs" /><Compile Include="$GAME/Scripts/*.cs" /><Reference Include="SageScriptCore"><HintPath>$OUT/core/bin/Release/net10.0/SageScriptCore.dll</HintPath></Reference></ItemGroup>
  <ItemGroup><Using Include="Sage" /><Using Include="Sage.UI" /><Using Include="Sage.Api" Static="true" /><Using Include="System.Numerics" /></ItemGroup>
</Project>
XML
dotnet build -c Release game/GameScripts.csproj | grep -E "error|Build succeeded" || true
cp "$HERE/Program.cs" run/Program.cs; sed "s|\$(CoreDll)|$OUT/core/bin/Release/net10.0/SageScriptCore.dll|" "$HERE/Run.csproj.template" > run/Run.csproj
dotnet build -c Release run/Run.csproj >/dev/null
dotnet run --no-build -c Release --project run/Run.csproj -- "$OUT/game/bin/Release/net10.0/GameScripts.dll" "$GAME/Assets" "Emberfall"
