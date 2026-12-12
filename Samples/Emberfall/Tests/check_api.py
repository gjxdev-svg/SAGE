import os
import re, glob, os, sys
R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..")); G = R + "/Samples/Emberfall"
core_files = {f: open(f).read() for f in glob.glob(R + "/Scripts/SageScriptCore/**/*.cs", recursive=True)}
core = "\n".join(core_files.values())
mine = "\n".join(open(f).read() for f in glob.glob(G + "/Scripts/*.cs"))
mine = re.sub(r'//.*', '', mine)
errs = []

def body_of(name):
    # grab text from the type declaration to the matching close brace (or the line for primary-ctor records)
    out = []
    for m in re.finditer(r'(?:class|struct|record(?: struct)?|enum)\s+' + name + r'\b', core):
        i = core.find('{', m.end()); semi = core.find(';', m.end())
        if i == -1 or (semi != -1 and semi < i and '{' not in core[m.end():semi]):
            out.append(core[m.start():semi + 1]); continue
        d = 0; j = i
        while j < len(core):
            if core[j] == '{': d += 1
            elif core[j] == '}':
                d -= 1
                if d == 0: break
            j += 1
        out.append(core[m.start():j + 1])
    return "\n".join(out)

def members(name, seen=None):
    seen = seen or set()
    if name in seen: return set()
    seen.add(name)
    b = body_of(name)
    s = set(re.findall(r'\b([A-Za-z_]\w*)\s*(?:\(|<[^>]*>\s*\(|\{|=>|=|;|,|\))', b))
    s |= set(re.findall(r'\b([A-Za-z_]\w*)\b', re.sub(r'[^\n]*\n', lambda m: m.group(0) if 'public' in m.group(0) or 'internal' in m.group(0) else '\n', b)))
    m = re.search(r'(?:class|struct|record(?: struct)?)\s+' + name + r'\b[^{;]*?:\s*([\w<>, ]+?)\s*(?:\{|;|where)', core)
    if m:
        for base in re.split(r'\s*,\s*', m.group(1)):
            base = base.split('<')[0].strip()
            if base: s |= members(base, seen)
    return s

types = ["Ui","Theme","Canvas","Painter","Widget","Panel","Label","Button","Image","ProgressBar","Slider","Toggle","InputField","Stepper","Dropdown","ListBox","ScrollView","TabView","Joystick","Separator","Spacer","Sound","Voice","Mixer","Clock","SaveData","Assets","Probe","Maths","Diag","Rect","Color","Entity","RaycastHit2D"]
for t in types:
    if not body_of(t): print("no body for", t); continue
    mem = members(t)
    for m in re.finditer(r'\b' + t + r'\.([A-Za-z_]\w*)', mine):
        if m.group(1) not in mem: errs.append(f"{t}.{m.group(1)} not found")
# Ui.Theme.X
theme = members("Theme") | members("UiTheme") | members("UITheme")
for m in re.finditer(r'(?:Ui\.Theme|theme|p\.Theme|\bt)\.([A-Z]\w*)', mine):
    pass
# object initializers
for m in re.finditer(r'new\s+(Panel|Label|Button|Image|ProgressBar|Slider|Toggle|InputField|Stepper|Dropdown|ListBox|ScrollView|TabView|Joystick|Separator|Spacer|MiniMap)\b\s*(?:\([^)]*\))?\s*\{', mine):
    t = m.group(1)
    d = 0; i = m.end() - 1; j = i
    while True:
        if mine[j] == '{': d += 1
        elif mine[j] == '}':
            d -= 1
            if d == 0: break
        j += 1
    inner = mine[i + 1:j]
    # top-level assignments only
    depth = 0; cur = ""; parts = []
    for ch in inner:
        if ch in "({[": depth += 1
        if ch in ")}]": depth -= 1
        if ch == ',' and depth == 0: parts.append(cur); cur = ""
        else: cur += ch
    parts.append(cur)
    mem = members(t) | (members("Widget") if t != "MiniMap" else members("Widget"))
    for p in parts:
        mm = re.match(r'\s*(\w+)\s*=', p)
        if mm and mm.group(1) not in mem: errs.append(f"initializer {t}.{mm.group(1)} not found")
# Entity extension members called on entities: gather all extension method names
ext = set(re.findall(r'public static [\w<>\[\]?,() ]+ (\w+)(?:<\w+>)?\(this Entity', core)) | members("Entity")
# Api free functions
api = set(re.findall(r'public static [\w<>\[\]?,() .]+ (\w+)(?:<[^>]*>)?\s*\(', core))
print("api funcs known:", len(api), "entity ext:", len(ext))
for name in ["Spawn","Instantiate","Find","FindAll","FindScript","FindScripts","SetStats","ConsumeCrateRain","RestartLevel","ToggleDebugDraw","LevelSize","SpawnCount","TryGetSpawn","GetContacts","BodyCount","SetGravity","SetCamera","FollowCamera","SetCameraHeight","CameraPosition","CameraHalfSize","ScreenSize","ScreenDensity","DrawText","MeasureText","Rumble","Bind","Held","Pressed","Log","LogWarning","PrintWarning","PrintError","RandomNumber","RandomInt","RandomChance","RandomDirection","Remap","InverseLerp","SmoothStep","PingPong","Repeat","Clamp01","Clamp","Sign","Abs","Min","Max","MoveTowards","Distance","GameTime","DeltaTime","AddPhysics","AddCollider","AddCircleCollider","AddTriggerBox","SetVelocity","Velocity","Position","SetPosition","SetSize","SetColor","Flip","Destroy","SetEnabled","PlayAnimation","StopAnimation","SetAnimationGrid","OnGround"]:
    if name not in api: errs.append(f"Api.{name} missing")
for name in ["SetActive","Teleport","AddScript","GetScript","TryGetScript","HasScript","SendMessage","Is","CompareTag","DistanceTo","MoveTowards","MoveBy","DestroyAfter","Mass","AddForce","AddImpulse","SetAngularVelocity","Exists","Flip","SetColor","SetSize","SetPosition","Velocity","SetVelocity","Position","AddPhysics","AddCircleCollider","Destroy","OnGround","SetEnabled"]:
    if name not in ext: errs.append(f"Entity.{name} missing")
print("DEEP ERRORS:", len(errs))
for e in sorted(set(errs)): print(" -", e)
sys.exit(1 if errs else 0)
