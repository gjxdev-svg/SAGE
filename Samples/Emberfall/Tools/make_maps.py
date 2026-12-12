import os
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Assets", "Maps")

class Lvl:
    def __init__(self, w, h, title, legend=True):
        self.w, self.h, self.title = w, h, title
        self.g = [['.'] * w for _ in range(h)]
        self.hints = []
    def put(self, x, y, ch):
        assert 0 <= x < self.w and 0 <= y < self.h, (x, y, ch)
        self.g[self.h - 1 - y][x] = ch
    def get(self, x, y):
        return self.g[self.h - 1 - y][x]
    def rect(self, x0, x1, y0, y1, ch):
        for x in range(x0, x1 + 1):
            for y in range(y0, y1 + 1):
                self.put(x, y, ch)
    def ground(self, pits=()):
        for x in range(self.w):
            if any(a <= x <= b for a, b in pits):
                continue
            self.put(x, 0, '#'); self.put(x, 1, '#')
    def walls(self):
        self.rect(0, 0, 0, self.h - 1, '#')
        self.rect(self.w - 1, self.w - 1, 0, self.h - 1, '#')
    def ceiling(self, x0, x1, rows=2):
        self.rect(x0, x1, self.h - rows, self.h - 1, '#')
    def bricks(self, x0, x1, y):
        self.rect(x0, x1, y, y, 'b')
    def coins(self, xs, y):
        for x in xs:
            self.put(x, y, 'o')
    def arc(self, x0, y, n=5, lift=1):
        for i in range(n):
            d = min(i, n - 1 - i)
            self.put(x0 + i, y + min(d, lift + 1), 'o')
    def hint(self, x, y, text):
        self.put(x, y, 'i'); self.hints.append((x, text))
    def save(self, name):
        # hints come out in the order their signs appear left to right
        order = sorted(self.hints)
        lines = [f"; {self.title}",
                 "; .  empty   #  ground   b  brick   P  start   o  coin   +  heart   k  key   D  door   C  beacon",
                 "; ^  spike   v  pulsing spike   c  crate   e  slime   z  bat   t  turret   s  saw",
                 "; u  lift up/down   h  lift left/right   j  bounce pad   w  wind fan   i  sign   F  goal"]
        for _, t in order:
            lines.append(";hint " + t)
        lines += [''.join(r) for r in self.g]
        with open(os.path.join(OUT, name), 'w') as f:
            f.write('\n'.join(lines) + '\n')
        print(name, self.w, 'x', self.h)

# ---------------------------------------------------------------- level 1
L = Lvl(96, 14, "Cinder Gate")
L.ground(pits=[(26, 28), (55, 57)])
L.walls()
L.put(3, 2, 'P')
L.hint(5, 2, "A / D or the arrow keys to run. Space jumps, hold it for height.")
L.arc(8, 3, 5)
L.hint(14, 2, "Hold Shift to dash. A dash smashes crates and shoves enemies.")
L.put(17, 2, 'c'); L.put(17, 3, 'c')
L.put(19, 2, 'o'); L.put(20, 2, 'o')
L.put(21, 2, '^'); L.put(22, 2, '^')
L.hint(24, 2, "Press jump again in the air to double jump.")
L.put(27, 5, 'o'); L.put(26, 4, 'o'); L.put(28, 4, 'o')
L.put(32, 2, 'C')
L.bricks(38, 43, 3)
L.coins(range(39, 43), 4)
L.put(35, 2, '+')
L.put(48, 2, 'e')
L.put(50, 2, 'j')
L.bricks(51, 56, 7)
L.coins([52, 53, 54, 55], 8)
L.hint(45, 2, "Land on slimes from above to squash them.")
L.put(60, 2, 'C')
L.hint(62, 2, "Spikes that flicker are only deadly part of the time.")
L.rect(64, 66, 2, 2, 'v')
# stairs up to the key
L.put(69, 2, 'b'); L.rect(70, 70, 2, 3, 'b'); L.rect(71, 71, 2, 4, 'b')
L.bricks(72, 76, 4)
L.hint(67, 2, "The key opens the door at the end of the map.")
L.put(74, 5, 'k')
L.put(79, 2, 'e')
L.rect(84, 84, 2, 13, 'D')
L.hint(87, 2, "Touch the flag to finish. Fewer deaths and a quick time earn stars.")
L.put(91, 2, 'F')
L.coins([86, 88], 2)
L.save("world1.txt")

# ---------------------------------------------------------------- level 2
L = Lvl(118, 16, "Hollow Mines")
L.ground(pits=[(24, 35), (78, 80)])
L.walls()
L.put(3, 2, 'P')
L.hint(6, 2, "Moving platforms carry you. Step on when it swings close.")
L.coins([8, 9, 10, 11], 2)
L.put(26, 3, 'h')
L.coins([28, 30, 32], 6)
L.put(38, 2, 'C')
L.hint(40, 2, "Bats wake up when you get close. Dash through or stomp them.")
L.ceiling(40, 76)
L.bricks(44, 47, 5); L.coins([45, 46], 6)
L.put(46, 8, 'z')
L.bricks(52, 55, 5); L.put(53, 6, '+'); L.put(54, 6, 'o')
L.put(56, 10, 'z')
L.bricks(60, 63, 5); L.coins([61, 62], 6)
L.put(66, 7, 'z')
L.rect(70, 70, 2, 5, 'b')
L.put(70, 6, 't')
L.hint(68, 2, "Turrets only fire when they can see you. Break the line of sight.")
L.rect(72, 76, 2, 2, 'v')
L.coins([73, 74, 75], 4)
L.put(84, 2, 'C')
L.put(88, 2, 'j')
L.bricks(90, 94, 9)
L.put(92, 10, 'k')
L.coins([90, 91, 93, 94], 10)
L.hint(86, 2, "Bounce pads fling you high. Hold jump for extra lift.")
L.ceiling(100, 116)
L.put(101, 2, 's'); L.put(107, 2, 's')
L.coins([103, 104, 105], 4)
L.put(98, 2, 'C')
L.rect(112, 112, 2, 13, 'D')
L.put(115, 2, 'F')
L.save("world2.txt")

# ---------------------------------------------------------------- level 3
L = Lvl(104, 24, "Ashen Spire")
L.ground(pits=[(20, 22)] + [(x, x) for x in range(64, 103)])
L.walls()
L.ceiling(0, 103)
L.put(3, 2, 'P')
L.put(10, 2, 'c'); L.put(11, 2, 'c'); L.put(11, 3, 'c')
L.put(14, 2, 'e')
L.hint(8, 2, "The Spire is lighter than the mines: gravity pulls less up here.")
L.bricks(16, 19, 4); L.coins([17, 18], 5)
L.bricks(23, 26, 6); L.coins([24, 25], 7)
L.bricks(29, 32, 8); L.put(30, 9, '+')
L.rect(24, 26, 2, 2, '^')
L.put(36, 2, 'C')
L.hint(40, 2, "Wind fans lift you. Steer while you rise to land on the ledge.")
L.put(44, 2, 'w')
L.bricks(46, 64, 11)
L.put(47, 12, 'C')
L.put(50, 15, 'z')
L.coins([49, 50, 51, 52], 12)
L.rect(54, 55, 12, 12, '^')
L.rect(58, 59, 12, 12, 'v')
L.put(62, 12, 't')
L.put(64, 12, 'j')
L.bricks(66, 70, 17); L.coins([67, 68, 69], 18)
L.put(72, 21, 'z')
L.bricks(74, 78, 17); L.put(76, 18, 's')
L.bricks(82, 86, 17); L.put(84, 18, '+')
L.put(84, 21, 'z')
L.bricks(90, 101, 17)
L.put(91, 18, 'C')
L.hint(93, 18, "Last stretch. Dash across the final gap if you must.")
L.put(98, 18, 'F')
L.coins([94, 95, 96], 18)
L.save("world3.txt")
