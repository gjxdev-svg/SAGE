import os
import re, json, glob, os, sys
R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
G = R + "/Samples/Emberfall"
core = ""
for f in glob.glob(R + "/Scripts/SageScriptCore/**/*.cs", recursive=True):
    core += open(f).read() + "\n"
mine = {f: open(f).read() for f in glob.glob(G + "/Scripts/*.cs")}
allmine = "\n".join(mine.values())
errors = []
def err(m): errors.append(m)

# ---- declared names: everything declared in core or mine
decl = set(re.findall(r'\b([A-Za-z_]\w*)\b', ""))
def declared(src):
    s = set()
    s |= set(re.findall(r'(?:class|struct|enum|record|interface|delegate)\s+(?:struct\s+)?([A-Za-z_]\w*)', src))
    s |= set(re.findall(r'[\w>\]\?]\s+([A-Za-z_]\w*)\s*(?:\(|<[^>]*>\s*\(|\{|=>|=|;)', src))
    s |= set(re.findall(r'\b([A-Z]\w*)\s*[,=]', src))  # enum members / fields
    s |= set(re.findall(r'(?:\bvar|\bout)\s+([A-Za-z_]\w*)', src))
    return s
names_core = declared(core)
names_mine = declared(allmine)
# enum members and extension members in core
names_core |= set(re.findall(r'\b(?:static|extension)\b[^;{]*?\b([a-z]\w*)\b\s*(?:=>|\{)', core))
bcl = set("""
Math MathF Array List Dictionary Queue HashSet Span string int float bool char double ulong long object var void new null true false this base return if else for foreach while switch case break continue default yield in is not and or out ref params const static readonly public private protected internal sealed override abstract virtual partial class struct enum record using namespace typeof nameof sizeof stackalloc as try catch finally throw lock await async delegate get set value
Length Count Add Remove RemoveAt Contains Sum Max Min Select Where Take OrderByDescending ToList ToArray FindIndex GetValueOrDefault Split Substring StartsWith Replace Trim ToString Join Clear Enqueue Dequeue TryParse Parse Combine GetFileNameWithoutExtension Any All First FirstOrDefault Exit
CultureInfo InvariantCulture NumberStyles Integer StringSplitOptions RemoveEmptyEntries IEnumerator IEnumerable Action Func Span Path File Console Environment StackAlloc Clamp Abs Sign Floor Ceiling Round Sqrt Sin Cos PI Pow Exp
X Y Z W
Collections Globalization Return entity Header IsNullOrEmpty Complete NewBest UnitY Zero H Mode
""".split())
ctrl_names = set(re.findall(r'^(\w+)(?:\s*\(\w+\))?\s*=', open(G + '/Scripts/controls.input').read(), re.M))
known = names_core | names_mine | bcl | ctrl_names

# ---- identifiers called or accessed
skip_words = set("if for foreach while switch catch using lock fixed return typeof nameof sizeof new when".split())
for f, src in mine.items():
    code = re.sub(r'//.*', '', src)
    code = re.sub(r'"(?:\\.|[^"\\])*"', '""', code)
    for m in re.finditer(r'\b([A-Za-z_]\w*)\s*(?:<[^<>()]*>)?\s*\(', code):
        n = m.group(1)
        if n in skip_words or n in known: continue
        if n[0].islower() and n in ("get","set"): continue
        err(f"{os.path.basename(f)}: call to unknown '{n}('")
    for m in re.finditer(r'\.([A-Za-z_]\w*)\b', code):
        n = m.group(1)
        if n in known or n.isdigit(): continue
        err(f"{os.path.basename(f)}: unknown member '.{n}'")

# ---- script classes vs AddScript strings
classes = set(re.findall(r'class\s+(\w+)\s*:\s*Script', allmine))
for n in re.findall(r'AddScript\("(\w+)"\)', allmine):
    if n not in classes: err(f"AddScript('{n}') has no Script class")
for pf in glob.glob(G + "/Assets/Prefabs/*.prefab"):
    j = json.load(open(pf))
    cn = j["root"]["components"]["Script"]["className"]
    if cn not in classes: err(f"{pf}: className {cn} missing")
sj = json.load(open(G + "/scene_scripts.json"))
for o in sj["objects"]:
    if o["script"] not in classes: err("scene_scripts: " + o["script"])
sc = json.load(open(G + "/Assets/Scenes/Main.scene"))
for e in sc["entities"]:
    s = e["components"].get("Script")
    if s and s["className"] not in classes: err("Main.scene script " + s["className"])

# ---- audio clips
clips = {os.path.splitext(os.path.basename(f))[0] for f in glob.glob(G + "/Assets/Audio/*.wav")}
used = set(re.findall(r'(?:Sound\.(?:Play|PlayAt|PlayMusic|PlayVaried))\("(\w+)"', allmine))
used |= set(re.findall(r'PlayMusic\("(\w+)"', allmine))
for u in used:
    if u not in clips: err("sound clip missing: " + u)
for a in glob.glob(G + "/Assets/**/*.asset", recursive=True):
    j = json.load(open(a))
    m = j["fields"].get("Music")
    if m and m not in clips: err(f"{a}: music {m} missing")
    mf = j["fields"].get("MapFile")
    if mf and not os.path.exists(G + "/Assets/" + mf): err(f"{a}: map {mf} missing")
sc_audio = [e["components"]["AudioSource"]["clip"] for e in sc["entities"] if "AudioSource" in e["components"]]
for c in sc_audio:
    if c not in clips: err("scene audio clip missing " + c)

# ---- ui / maps referenced by path
for p in re.findall(r'Canvas\.Load\("(\w+)"\)', allmine):
    if not os.path.exists(f"{G}/Assets/UI/{p}.ui"): err("missing ui " + p)
for p in re.findall(r'ReadText\("([^"]+)"\)', allmine):
    if not os.path.exists(f"{G}/Assets/{p}"): err("missing text asset " + p)
for p in re.findall(r'FindWidget<\w+>\("(\w+)"\)', allmine):
    ok = any(f'"Name": "{p}"' in open(u).read() for u in glob.glob(G + "/Assets/UI/*.ui"))
    if not ok: err("ui widget name not found in any .ui: " + p)

# ---- data assets vs classes
def fields_of(cls):
    m = re.search(r'class\s+' + cls + r'\b.*?\n\}', allmine, re.S)
    body = m.group(0)
    return set(re.findall(r'public\s+[\w<>?\[\]]+\s+(\w+)\s*(?:=|;)', body))
for a in glob.glob(G + "/Assets/**/*.asset", recursive=True):
    j = json.load(open(a)); cls = j["type"]
    fl = fields_of(cls)
    for k in j["fields"]:
        if k not in fl: err(f"{a}: field {k} not on {cls}")
    for k in fl:
        if k not in j["fields"]: print("note: default used for", os.path.basename(a), k)
    for k, v in j["fields"].items():
        if isinstance(v, str) and "/" in v and not v.startswith("Maps/"):
            if not os.path.exists(G + "/Assets/" + v + ".asset"): err(f"{a}: ref {v} missing")

# ---- Actions
ctrl = open(G + "/Scripts/controls.input").read()
acts = set(re.findall(r'^(\w+)(?:\s*\(\w+\))?\s*=', ctrl, re.M))
for a in set(re.findall(r'Actions\.(\w+)', allmine)):
    if a not in acts: err("unknown action " + a)

# ---- map sanity
for mp in glob.glob(G + "/Assets/Maps/*.txt"):
    rows = [l for l in open(mp).read().split("\n") if l and not l.startswith(";")]
    w = {len(r) for r in rows}
    if len(w) != 1: err(f"{mp}: ragged rows {w}")
    for ch in set("".join(rows)):
        if ch not in ".#bPo+kDC^vceztsuhjwiF": err(f"{mp}: bad symbol {ch}")
    txt = "".join(rows)
    if txt.count("P") != 1 or txt.count("F") != 1: err(f"{mp}: needs exactly one P and one F")
    hints = sum(1 for l in open(mp) if l.startswith(";hint"))
    if hints != txt.count("i"): err(f"{mp}: {hints} hints vs {txt.count('i')} signs")

print("ERRORS:", len(errors))
for e in sorted(set(errors)): print(" -", e)
sys.exit(1 if errors else 0)
