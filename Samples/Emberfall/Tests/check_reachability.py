import heapq, math, sys, glob, os
G = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Assets", "Maps") + os.sep
DT = 1/60
PW, PH, POFF = 0.6, 0.9, -0.05       # collider size and y offset from the entity centre
MOVE, GACC, AACC = 7.5, 80.0, 45.0
JUMP, HOLD, FALLM, AIRJ = 14.5, 0.22, 1.5, 1
DASH_V, DASH_T, DASH_CD = 17.0, 0.16, 0.55
BOUNCE = 21.0

def load(name):
    rows = [l for l in open(G + name).read().split("\n") if l and not l.startswith(";")]
    h, w = len(rows), len(rows[0])
    grid = {}
    for r, line in enumerate(rows):
        for c, ch in enumerate(line):
            grid[(c, h - 1 - r)] = ch
    return grid, w, h

def run(name, gravity):
    grid, W, H = load(name)
    def at(c, r): return grid.get((c, r), '#' if c < 0 or c >= W else '.')
    start = [k for k, v in grid.items() if v == 'P'][0]
    goal = [k for k, v in grid.items() if v == 'F'][0]
    keys = [k for k, v in grid.items() if v == 'k']
    lethal = {'^', 'v'}
    pads = [k for k, v in grid.items() if v == 'j']
    fans = [k for k, v in grid.items() if v == 'w']
    lifts = [(k, v) for k, v in grid.items() if v in 'hu']
    def solid(c, r, door_open):
        ch = at(c, r)
        if ch in '#bc': return True
        if ch == 'D': return not door_open
        return False
    def lift_solid(x0, x1, y0, y1):
        for (c, r), v in lifts:
            if v == 'h': lx0, lx1, ly0, ly1 = c - 0.75, c + 7 + 1.75, r + 0.3, r + 0.7
            else: lx0, lx1, ly0, ly1 = c - 0.75, c + 1.75, r + 0.3, r + 5.7
            if x1 > lx0 and x0 < lx1 and y1 > ly0 and y0 < ly1: return True
        return False
    def box_hits(x, y, door_open):
        x0, x1 = x - PW/2, x + PW/2
        y0, y1 = y + POFF - PH/2, y + POFF + PH/2
        for c in range(math.floor(x0), math.floor(x1) + 1):
            for r in range(math.floor(y0), math.floor(y1) + 1):
                if solid(c, r, door_open): return 'solid'
                if at(c, r) in lethal: return 'dead'
        if lift_solid(x0, x1, y0, y1): return 'solid'
        return None
    def blocked(x, y, d): return box_hits(x, y, d) == 'solid'
    def step(s, act, d_open):
        x, y, vx, vy, jh, aj, dash, cd, coy, launch = s
        dirx, jump, dashdir = act
        g = gravity
        grounded = blocked(x, y - 0.02, d_open)
        coy = 0.1 if grounded else coy - DT
        if grounded: aj = AIRJ
        if dashdir is not None and cd <= 0 and dash <= 0:
            dash = DASH_T; cd = DASH_CD; dd = dashdir
        else: dd = None
        if dash > 0:
            if dd is None: dd = s[-1] if False else (1, 0)
        cd -= DT
        # unit dash vector memory stored in jh slot isn't needed: re-derive from vx,vy sign
        if dash > 0:
            if dashdir is not None: ddx, ddy = dashdir
            else: ddx, ddy = (1 if vx >= 0 else -1, 0) if abs(vy) < 17*0.3 else (0, 1 if vy > 0 else -1)
            vx, vy = ddx * DASH_V, ddy * DASH_V
            dash -= DT
        else:
            acc = (GACC if grounded else AACC) * DT
            tgt = dirx * MOVE
            vx = min(vx + acc, tgt) if vx < tgt else max(vx - acc, tgt)
            jh -= DT; launch -= DT
            if jump == 'press':
                if coy > 0:
                    vy = JUMP; jh = HOLD; coy = 0
                elif aj > 0:
                    aj -= 1; vy = JUMP * 0.88; jh = HOLD
            cut = (jump == 'none') or jh <= 0
            infan = any(abs(x - (c + 0.5)) < 0.8 and (r - 0.2) - 0.5 <= y <= (r - 0.2) + 10.5 for c, r in fans)
            if vy > 0 and cut and launch <= 0 and not infan: vy *= 0.85
            elif vy < 0: vy += g * (FALLM - 1) * DT
            if infan:
                vy += (abs(g) + 20) * DT
                vy = min(vy, 9.0)
        vy = max(vy, -28.0)
        # physics: gravity then move
        if dash <= 0 or True:
            vy += g * DT if dash <= 0 else 0
        for c, r in pads:
            if abs(x - (c + 0.5)) < 0.6 and abs(y - (r + 0.15)) < 0.7 and vy <= 0.5:
                vy = BOUNCE; launch = BOUNCE / 32
        nx = x + vx * DT
        if blocked(nx, y, d_open): nx = x; vx = 0
        ny = y + vy * DT
        if blocked(nx, ny, d_open): ny = y; vy = 0 if vy < 0 or True else vy
        if box_hits(nx, ny, d_open) == 'dead' or ny < -6: return None
        return (nx, ny, vx, vy, jh, aj, dash, cd, coy, launch)
    actions = []
    for dx in (-1, 0, 1):
        for j in ('none', 'hold', 'press'):
            actions.append((dx, j, None))
    for dd in [(1,0),(-1,0),(0,1),(1,1),(-1,1)]:
        actions.append((0 if dd[0]==0 else dd[0], 'none', (dd[0]*0.7071 if dd[1] else dd[0]*1.0, dd[1]*0.7071 if dd[0] else dd[1]*1.0)))
    def q(s):
        x, y, vx, vy, jh, aj, dash, cd, coy, launch = s
        return (round(x * 3), round(y * 3), round(vx / 2.5), round(vy / 3), aj, dash > 0, cd > 0, coy > 0)
    def search(src, target_pred, d_open, tx, ty, limit=40000):
        s0 = (src[0] + 0.5, src[1] + 0.5, 0, 0, 0, AIRJ, 0, 0, 0, 0)
        seen = {q(s0)}
        pq = [(abs(tx - s0[0]) + abs(ty - s0[1]), 0, s0)]
        n = 0; best = 1e9
        while pq and n < limit:
            h, _, s = heapq.heappop(pq); n += 1
            if target_pred(s): return True, s
            for act in actions:
                st = s
                ok = True
                for f in range(6):
                    a = act if f == 0 else (act[0], 'hold' if act[1] == 'press' else act[1], act[2] if (f == 0 and act[2]) else None)
                    st = step(st, a, d_open)
                    if st is None: ok = False; break
                if not ok: continue
                k = q(st)
                if k in seen: continue
                seen.add(k)
                hh = abs(tx - st[0]) + abs(ty - st[1]) * 0.5
                heapq.heappush(pq, (hh, n, st))
        return False, None
    near = lambda tx, ty: (lambda s: abs(s[0] - (tx + 0.5)) < 0.7 and abs(s[1] - (ty + 0.5)) < 1.2)
    if keys:
        ok, s = search(start, near(*keys[0]), False, keys[0][0] + 0.5, keys[0][1] + 0.5)
        print(f"  start -> key: {'OK' if ok else 'UNREACHABLE'}")
        if not ok: return False
        ok, s = search(keys[0], near(*goal), True, goal[0] + 0.5, goal[1] + 0.5)
        print(f"  key -> goal: {'OK' if ok else 'UNREACHABLE'}")
        return ok
    ok, s = search(start, near(*goal), False, goal[0] + 0.5, goal[1] + 0.5)
    print(f"  start -> goal: {'OK' if ok else 'UNREACHABLE'}")
    return ok

res = {}
for name, g in (("world1.txt", -32.0), ("world2.txt", -32.0), ("world3.txt", -26.0)):
    print(name)
    res[name] = run(name, g)
sys.exit(0 if all(res.values()) else 1)
