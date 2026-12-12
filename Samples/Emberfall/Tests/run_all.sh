#!/bin/sh
# Offline checks for Emberfall. Needs only python3. The real compile happens in the editor (see README).
cd "$(dirname "$0")" || exit 1
set -e
echo "== project consistency (names, assets, maps, input actions)"; python3 check_project.py
echo "== engine API usage (every widget property and Api call exists)"; python3 check_api.py
echo "== stage reachability (movement simulation, takes about a minute)"; python3 check_reachability.py
echo "== win screen (all three stages)"; python3 check_win_flow.py
if command -v dotnet >/dev/null; then echo "== headless run of the real scripts (all three win screens)"; sh headless/run.sh; fi
echo "ALL CHECKS PASSED"
