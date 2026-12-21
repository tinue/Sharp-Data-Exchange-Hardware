"""A small two-layer maze router for pcb.py: plain geometry in mm, knows nothing of KiCad.

Copper is a list of shapes. A job joins the pads of one net, or takes one pad to a via into the ground plane. A job may
cross another job's tracks at a price; the other one is then taken out and routed again.
"""
import heapq
import math
from collections import defaultdict, deque

GRID = .2
CLEARANCE = .2
SLACK = .05          # a track runs between the grid's points, so keep a little more
VIA, VIA_HOLE = .6, .3
VIA_COST, BACK_COST = 12, 1.6  # in grid steps: the back is for the ground plane, so tracks prefer the front


class Router:
    def __init__(self, width, height, edge=.5):
        self.w, self.h, self.edge = width, height, edge
        self.nx, self.ny = int(width / GRID) + 1, int(height / GRID) + 1
        self.pads = []      # (net, layers, x0, y0, x1, y1, through-hole)
        self.keepouts = []  # (layers, x0, y0, x1, y1)
        self.tracks = {}    # job -> [("track", layer, x0, y0, x1, y1, width) or ("via", x, y)]
        self.history = defaultdict(float)

    def pad(self, net, layers, x, y, sx, sy, through):
        self.pads.append((net, layers, x - sx / 2, y - sy / 2, x + sx / 2, y + sy / 2, through))

    def cells(self, x0, y0, x1, y1, r=0.0):
        """The grid's points closer than r to a rectangle."""
        for i in range(max(0, math.ceil((x0 - r) / GRID)), min(self.nx - 1, int((x1 + r) / GRID)) + 1):
            dx = max(x0 - i * GRID, 0, i * GRID - x1)
            for j in range(max(0, math.ceil((y0 - r) / GRID)), min(self.ny - 1, int((y1 + r) / GRID)) + 1):
                dy = max(y0 - j * GRID, 0, j * GRID - y1)
                if dx * dx + dy * dy <= r * r + 1e-9:
                    yield i, j

    def near(self, x0, y0, x1, y1, r):
        """The grid's points closer than r to a line."""
        length = (x1 - x0) ** 2 + (y1 - y0) ** 2
        for i, j in self.cells(min(x0, x1), min(y0, y1), max(x0, x1), max(y0, y1), r):
            x, y = i * GRID, j * GRID
            t = max(0, min(1, ((x - x0) * (x1 - x0) + (y - y0) * (y1 - y0)) / length)) if length else 0
            if math.hypot(x - x0 - t * (x1 - x0), y - y0 - t * (y1 - y0)) < r:
                yield i, j

    def maps(self, job, net, width):
        """What blocks a track and a via, and which other jobs are in the way where."""
        hard, novia, soft, softvia = set(), set(), defaultdict(set), defaultdict(set)
        rt, rv = width / 2 + CLEARANCE + SLACK, VIA / 2 + CLEARANCE + SLACK
        for n, layers, *box, through in self.pads:
            if n != net or n is None:
                for i, j in self.cells(*box, rt):
                    hard.update((l, i, j) for l in layers)
                novia.update(self.cells(*box, rv))
            else:
                novia.update(self.cells(*box, VIA / 2 + .1))
        for layers, *box in self.keepouts:
            for i, j in self.cells(*box, width / 2 + SLACK):
                hard.update((l, i, j) for l in layers)
            novia.update(self.cells(*box, VIA / 2 + SLACK))
        for other, items in self.tracks.items():
            if other[0] == net:
                for it in items:
                    if it[0] == "via":
                        novia.update(self.near(it[1], it[2], it[1], it[2], VIA_HOLE + .3))
                continue
            for it in items:
                if it[0] == "via":
                    _, x, y = it
                    for i, j in self.near(x, y, x, y, VIA / 2 + rt):
                        soft[0, i, j].add(other), soft[1, i, j].add(other)
                    for c in self.near(x, y, x, y, VIA / 2 + rv):
                        softvia[c].add(other)
                else:
                    _, l, *seg, w = it
                    for i, j in self.near(*seg, w / 2 + rt):
                        soft[l, i, j].add(other)
                    for c in self.near(*seg, w / 2 + rv):
                        softvia[c].add(other)
        return hard, novia, soft, softvia

    def search(self, start, goal, to_via, maps, width, price):
        hard, novia, soft, softvia = maps
        m = self.edge + width / 2
        x0, x1, y0, y1 = math.ceil(m / GRID), int((self.w - m) / GRID), math.ceil(m / GRID), int((self.h - m) / GRID)
        if goal:
            gx0, gx1 = min(c[1] for c in goal), max(c[1] for c in goal)
            gy0, gy1 = min(c[2] for c in goal), max(c[2] for c in goal)
        def rest(c):
            if not goal:
                return 0
            dx, dy = max(gx0 - c[1], 0, c[1] - gx1), max(gy0 - c[2], 0, c[2] - gy1)
            return max(dx, dy) + .414 * min(dx, dy)
        best, back, heap = {}, {}, []
        for c in start:
            if c not in hard:
                best[c] = 0
                heapq.heappush(heap, (rest(c), 0, c, None))
        done = set()
        while heap:
            _, g, c, came = heapq.heappop(heap)
            if c in done:
                continue
            done.add(c)
            back[c] = came
            l, i, j = c
            via_ok = (i, j) not in novia and x0 <= i <= x1 and y0 <= j <= y1
            if c in goal or (to_via and via_ok and not softvia.get((i, j))):
                path = [c]
                while back[path[-1]] is not None:
                    path.append(back[path[-1]])
                return path[::-1]
            steps = []
            for di, dj in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)):
                n = (l, i + di, j + dj)
                if x0 <= n[1] <= x1 and y0 <= n[2] <= y1 and n not in hard:
                    turn = .3 if came and came[0] == l and (i - came[1], j - came[2]) != (di, dj) else 0
                    steps.append((n, math.hypot(di, dj) * (BACK_COST if l else 1) + turn + price * len(soft.get(n, ())) + self.history[n]))
            if via_ok and not to_via:
                n = (1 - l, i, j)
                if n not in hard:
                    steps.append((n, VIA_COST + 4 * price * len(softvia.get((i, j), ()))))
            for n, cost in steps:
                if n not in done and g + cost < best.get(n, 1e9):
                    best[n] = g + cost
                    heapq.heappush(heap, (g + cost + rest(n), g + cost, n, c))
        return None

    def route(self, job, price):
        """job: (net, pad index or None, width). Gives the jobs it had to cross."""
        net, only, width = job
        maps = self.maps(job, net, width)
        hits, items = set(), []
        def inside(p):
            _, layers, *box, through = p
            if through:  # a round pad: not into the corners of its box
                x, y, r = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2, (box[2] - box[0]) / 4
                box = x - r, y - r, x + r, y + r
            return {(l, i, j) for i, j in self.cells(*box) for l in layers}
        groups = [inside(self.pads[only])] if only is not None else [inside(p) for p in self.pads if p[0] == net]
        assert all(groups), f"{net}: a pad without a grid point"
        tree = groups.pop(0)
        while groups or only is not None:
            goal = set().union(*groups) if groups else set()
            path = self.search(tree, goal, only is not None, maps, width, price)
            assert path, f"{net}: no way at all"
            for c in path:
                hits |= maps[2].get(c, set())
            for a, b in zip(path, path[1:]):
                if a[0] != b[0]:
                    items.append(("via", a[1] * GRID, a[2] * GRID))
                    hits |= maps[3].get(a[1:], set())
            run = [path[0]]
            for k in range(1, len(path)):  # corners only
                a, b = path[k - 1], path[k]
                c = path[k + 1] if k + 1 < len(path) else None
                if a[0] != b[0]:
                    run = [b]
                elif c is None or c[0] != b[0] or (c[1] - b[1], c[2] - b[2]) != (b[1] - a[1], b[2] - a[2]):
                    items.append(("track", b[0], run[0][1] * GRID, run[0][2] * GRID, b[1] * GRID, b[2] * GRID, width))
                    run = [b]
            tree |= set(path)
            if only is not None:
                items.append(("via", path[-1][1] * GRID, path[-1][2] * GRID))
                break
            for grp in [x for x in groups if x & tree]:
                tree |= grp
                groups.remove(grp)
        self.tracks[job] = items
        return hits

    def stitch(self, net, step):
        """Places for more vias of a net, about a step apart, where nothing else is."""
        hard, novia, _, softvia = self.maps(None, net, .3)
        m, found = self.edge + VIA / 2, []
        for i in range(math.ceil(m / GRID), int((self.w - m) / GRID) + 1):
            for j in range(math.ceil(m / GRID), int((self.h - m) / GRID) + 1):
                x, y = i * GRID, j * GRID
                if (i, j) not in novia and not softvia.get((i, j)) and all(math.hypot(x - a, y - b) >= step for a, b in found):
                    found.append((x, y))
        return found

    def run(self, jobs, limit=2500):
        queue, count = deque(jobs), 0
        while queue:
            job = queue.popleft()
            self.tracks.pop(job, None)
            count += 1
            assert count < limit, f"no solution after {limit} tries; left: {[j[0] for j in queue]}"
            for other in sorted(self.route(job, 3 + count / 15), key=str):
                for it in self.tracks.pop(other):
                    if it[0] == "track":  # a disputed place gets dearer
                        _, l, *seg, _ = it
                        for i, j in self.near(*seg, .15):
                            self.history[l, i, j] += .3
                queue.append(other)
        return count
