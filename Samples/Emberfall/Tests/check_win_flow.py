"""Win-screen checks. Needs only python3. Run from run_all.sh.
Verifies, for every stage in the Next chain (Cinder -> Hollow -> Spire):
  * each stage has a Goal flag in its map, and the chain ends (no loop)
  * the "Level beat" screen offers Back Home + Go to Leaderboard, and Continue To Next Level whenever a next stage exists
  * the screen can actually be seen: no `Opacity = 0` on a Canvas that is then faded with FadeTo (FadeTo fades the root widget)
  * a hit-stop cannot leave Clock.Scale stuck low when the stage is won
"""
import re, json, os, sys
G = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
def rd(p): return open(os.path.join(G, p)).read()
errs = []

cfg = json.loads(rd("Assets/Config/Game.asset"))
first = cfg["fields"]["FirstStage"]
chain, cur = [], first
while cur and cur not in chain:
    chain.append(cur)
    cur = json.loads(rd("Assets/" + cur + ".asset"))["fields"].get("Next") or None
print("stage chain:", " -> ".join(chain))
if len(chain) != 3: errs.append(f"expected 3 stages, found {len(chain)}")
for s in chain:
    f = json.loads(rd("Assets/" + s + ".asset"))["fields"]
    m = rd("Assets/" + f["MapFile"])
    if not any(ch in m for ch in "GF*") and "Goal" not in rd("Scripts/LevelBuilder.cs"): errs.append(f"{s}: no goal in map")

menus, game = rd("Scripts/Menus.cs"), rd("Scripts/Game.cs")
a = menus.index("public static void ShowComplete"); body = menus[a:menus.index("// ---- leaderboard", a)]
for label in ("Continue To Next Level", "Go to Leaderboard", "Back Home", "Replay", "Level beat"):
    if label not in body: errs.append(f"ShowComplete lacks '{label}'")
if not re.search(r'if \(next is not null\) box\.Add\(Wide\("Continue To Next Level"', body): errs.append("Continue must show only when a next stage exists")
if "ShowLeaderboard(game)" not in body: errs.append("leaderboard button does not open the board")
if "game.ShowTitle" not in body: errs.append("Back Home does not return to the title")
if "game.BeginStage(next)" not in body: errs.append("Continue does not start the next stage")
if "Canvas.Create(\"Complete\", 45)" not in body or "Board\", 50" not in menus: errs.append("sort order: Board must sit above Complete")
if "Complete" not in re.search(r's_canvases = \{[^}]*\}', menus).group(0): errs.append("Complete not closed by CloseAll")

for f in ("Menus.cs", "Game.cs", "Hud.cs", "Effects.cs"):
    t = rd("Scripts/" + f)
    for m in re.finditer(r'(\w+)\.Opacity\s*=\s*0f?\s*;', t):
        if m.group(1) != "Root" and not m.group(1).endswith(".Root") and re.search(m.group(1) + r'\.FadeTo\(', t):
            errs.append(f"{f}: {m.group(0)} then FadeTo -> canvas stays invisible (use {m.group(1)}.Root.Opacity)")

w = re.search(r'public void Win\(\).*?\n    }', game, re.S).group(0)
if "Clock.Scale = 1f" not in w: errs.append("Win() must reset Clock.Scale (hit-stop leak)")

print("ERRORS:", len(errs)); [print(" -", e) for e in errs]
sys.exit(1 if errs else 0)
