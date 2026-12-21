"""The circuit of schematic.py on a dot board: checks a placement and its wires against the netlist, then writes the two
drawings and the building instructions. The designs themselves are in perfboard.py and perfboard_long.py.
"""
import string
from collections import defaultdict
from html import escape
from pathlib import Path

from schematic import DATA, GATES, GPIO, PICO_GND, PORT, check, hue, parts as breadboard_parts

HERE = Path(__file__).parent
P, LEFT, TOP = 30, 70, 105  # the drawings' scale and margins


def at(hole):
    return int(hole[1:]), string.ascii_uppercase.index(hole[0]) + 1


def name(x, y):
    return f"{string.ascii_uppercase[y - 1]}{x}"


def cells(path):
    """Every hole that a wire or a part covers, in order."""
    points = [at(h) for h in path.split()]
    found = [points[0]]
    for (x, y), (x2, y2) in zip(points, points[1:]):
        assert (x == x2) != (y == y2), f"{path}: not straight"
        dx, dy = (x2 > x) - (x2 < x), (y2 > y) - (y2 < y)
        while (x, y) != (x2, y2):
            x, y = x + dx, y + dy
            found.append((x, y))
    return found


class Board:
    """One design. A hole is row and column, seen from the parts' side: A1 is top left."""

    def __init__(self, *, script, doc, drawings, cols, rows, pico_pin1, pico_pin40, j1_pin1, chip_pin1, use, probe, place, bare, insulated, caps, words):
        self.script, self.doc, self.drawings, self.cols, self.rows = script, doc, drawings, cols, rows
        self.pico_pin1, self.pico_pin40, self.j1_pin1, self.chip_pin1 = pico_pin1, pico_pin40, j1_pin1, chip_pin1
        self.use, self.probe, self.place, self.bare, self.insulated, self.words = use, probe, place, bare, insulated, words
        self.parts = dict(breadboard_parts) | {c: ("100n", "+5V", "GND", f"at {u}") for c, u in caps.items()}
        # Where each pin sits, and the net it must be on
        self.pin_at, self.want = {}, {}
        pico_net = dict(GPIO.values()) | {1: "UART_TX", 2: "UART_RX", 36: "+3V3", 40: "+5V"} | {p: "GND" for p in PICO_GND}
        for p in range(1, 41):
            self.pin(f"U1.{p}", self.pico_hole(p), pico_net.get(p))
        self.jx, self.jy = at(self.j1_pin1)
        for p, (_, net) in PORT.items():
            if p != 2:
                self.pin(f"J1.{p}", (self.jx, self.jy + p - 1), net)
        self.pin2 = (self.jx, self.jy + 1)
        for u, gates in self.use.items():
            self.pin(f"{u}.7", self.chip_hole(u, 7), "GND"), self.pin(f"{u}.14", self.chip_hole(u, 14), "+5V")
            for (oe, a, y), n in zip(GATES, gates):
                self.pin(f"{u}.{oe}", self.chip_hole(u, oe), "nOE_DATA" if n in DATA else "GND" if n else "supply")
                self.pin(f"{u}.{a}", self.chip_hole(u, a), f"A_{n}" if n in DATA else f"{n}_OUT" if n else "supply")
                self.pin(f"{u}.{y}", self.chip_hole(u, y), f"B_{n}" if n else None)
        for h, (f, net) in self.probe.items():
            self.pin(f"J2.{f}", at(h), net)
        for ref, path in self.place.items():
            h1, h2 = path.split()
            self.pin(f"{ref}.1", at(h1), self.parts[ref][1]), self.pin(f"{ref}.2", at(h2), self.parts[ref][2])

    def pin(self, ref, hole, net):
        x, y = hole
        assert 1 <= x <= self.cols and 1 <= y <= self.rows and (x not in (1, self.cols) or y not in (1, self.rows)), f"{ref} in {hole}"
        assert hole not in self.pin_at, f"{ref} and {self.pin_at[hole]} in {name(*hole)}"
        self.pin_at[hole], self.want[ref] = ref, net

    def pico_hole(self, p):
        (x, y), (x2, y2) = at(self.pico_pin1), at(self.pico_pin40)
        return (x + p - 1, y) if p <= 20 else (x2 + 40 - p, y2)

    def chip_hole(self, u, p):
        x, y = at(self.chip_pin1[u])
        return (x + p - 1, y) if p <= 7 else (x + 14 - p, y - 3)

    def verify(self):
        assert set(self.place) == set(self.parts)
        assert sorted(n for g in self.use.values() for n in g if n) == sorted(["IO1", "IO2", "DOUT", "DIN", "ACK", "XIN"])
        # Bodies: every hole under a part belongs to it alone
        body = {}

        def cover(ref, holes):
            for h in holes:
                assert h not in body, f"{ref} and {body[h]} overlap in {name(*h)}"
                body[h] = ref
        y1, y40 = at(self.pico_pin1)[1], at(self.pico_pin40)[1]
        assert y1 - y40 == 7
        cover("U1", [(x, y) for x in range(1, 21) for y in range(y40, y1 + 1)])
        for u in self.use:
            x, y = at(self.chip_pin1[u])
            cover(u, [(x + i, y - j) for i in range(7) for j in range(4)])
            assert y < y40 or y - 3 > y1 or x >= 24, f"{u} is in the way of the debug cable's plug"
        cover("J1", [(self.jx, self.jy + i) for i in range(11)])
        cover("J2", [at(h) for h in self.probe])
        assert all(at(h)[1] > y1 + 1 for h in self.probe), "the Pico is in the way of the probe's plug"
        for ref, path in self.place.items():
            assert len(cells(path)) == (5 if ref[0] == "R" else 3), f"{ref}: all resistors are bent alike"
            cover(ref, cells(path))
        # Bare wires: two nets never share a hole
        owner = {h: self.want[r] for h, r in self.pin_at.items()} | {self.pin2: "the Sharp's +6 V"}
        up = {}

        def root(x):
            while up.setdefault(x, x) != x:
                x = up[x]
            return x
        for net, path in self.bare:
            holes = cells(path)
            for h in holes:
                ok = owner.get(h, net) == net or owner[h] == "supply" and net in ("GND", "+5V")
                assert ok, f"{net} touches {owner[h]} in {name(*h)}"
                owner[h] = net
            for a in holes[1:]:
                assert root(a) != root(holes[0]), f"needless wire {net} {path}"
                up[root(a)] = root(holes[0])
        for net, a, b in self.insulated:
            assert root(at(a)) != root(at(b)), f"needless wire {net}"
            up[root(at(a))] = root(at(b))
        for p in PICO_GND[1:]:  # connected to each other on the Pico
            up[root(self.pico_hole(p))] = root(self.pico_hole(PICO_GND[0]))
        # What is connected, against what must be
        groups = defaultdict(set)
        for h, ref in self.pin_at.items():
            groups[root(h)].add(ref)
        seen = {}
        for refs in groups.values():
            on = {self.want[r] for r in refs} - {"supply"}
            assert len(on) == 1, f"connected: {sorted(refs)}"
            net = on.pop()
            if net is None:
                assert len(refs) == 1, f"must be open: {sorted(refs)}"
                continue
            assert net not in seen, f"{net} is in two pieces: {sorted(refs)} and {sorted(seen[net])}"
            assert len(refs) > 1, f"{net} goes nowhere"
            seen[net] = refs
        return seen

    def made_from(self):
        """Wire number -> the part whose leg is long enough to be the wire, or None."""
        free, use = {r for r in self.want if r[0] in "RC"}, {}
        for i in sorted(range(len(self.bare)), key=lambda i: -len(cells(self.bare[i][1]))):
            path = cells(self.bare[i][1])
            legs = [self.pin_at[h] for h in (path[0], path[-1]) if self.pin_at.get(h) in free]
            legs = [r for r in legs if len(path) - 1 <= (8 if r[0] == "R" else 3)]
            use[i] = legs[0] if legs else None
            free -= set(legs[:1])
        return use

    def drawing(self, solder):
        out = []
        X = lambda x: LEFT + ((self.cols + 1 - x) if solder else x) * P
        Y = lambda y: TOP + y * P
        W, H = LEFT + (self.cols + 1) * P + (80 if solder else 110), TOP + (self.rows + 1) * P + 110

        def text(x, y, s, size=11, anchor="middle", c="#222", bold=False, halo=False):
            style = f'font-size="{size}" text-anchor="{anchor}"' + (' font-weight="bold"' if bold else "")
            if halo:
                out.append(f'<text x="{x}" y="{y}" {style} fill="#fff" stroke="#fff" stroke-width="4">{escape(s)}</text>')
            out.append(f'<text x="{x}" y="{y}" {style} fill="{c}">{escape(s)}</text>')

        def box(x1, y1, x2, y2, fill, stroke, rx=4, extra=""):
            a, b = sorted((X(x1), X(x2)))
            out.append(f'<rect x="{a}" y="{Y(y1)}" width="{b - a}" height="{Y(y2) - Y(y1)}" rx="{rx}" fill="{fill}" stroke="{stroke}" {extra}/>')

        def dot(h, r, fill, stroke="none"):
            out.append(f'<circle cx="{X(h[0])}" cy="{Y(h[1])}" r="{r}" fill="{fill}" stroke="{stroke}"/>')

        text(30, 34, "Solder side, the board turned over sideways" if solder else "Parts' side, from above", 22, "start", bold=True)
        text(30, 56, f"MIRRORED: the Pico is at the right here. Thick lines: bare wires and bent legs. Dashed: the {len(self.insulated)} insulated wires. Wires join only at a common dot."
             if solder else "Pico with USB to the left, the Sharp to the right. Hole names: row letter, then column number.", 12.5, "start", "#c00" if solder else "#555", solder)
        text(30, 75, f"Generated by {self.script} and checked against the netlist.", 12.5, "start", "#555")
        box(.1, .1, self.cols + .7, self.rows + .9, "#f3f7ee", "#8aa07a", 6)
        for x in range(1, self.cols + 1):
            for y in (-.15, self.rows + 1.35):
                text(X(x), Y(y), str(x), 10.5, c="#555", bold=x % 5 == 0)
        for y in range(1, self.rows + 1):
            for x in (X(-.3), X(self.cols + (1.2 if not solder else 1.1))):
                if not solder and x > X(self.cols) and self.jy <= y <= self.jy + 10:
                    continue  # the header is there
                text(x, Y(y) + 4, string.ascii_uppercase[y - 1], 10.5, c="#555")
        for x in range(1, self.cols + 1):
            for y in range(1, self.rows + 1):
                if x not in (1, self.cols) or y not in (1, self.rows):
                    dot((x, y), 4.5, "#e3cf9a", "#c9b274")
        y40, y1 = at(self.pico_pin40)[1], at(self.pico_pin1)[1]
        names = {p: f"GP{g}" for g, (p, _) in GPIO.items()} | {p: "GND" for p in PICO_GND} | {1: "GP0", 2: "GP1", 36: "3V3", 40: "VBUS"}
        if not solder:
            box(.45, y40 - .6, 20.55, y1 + .6, "#2f7d4f", "#174a2c", 6)
            box(-.05, y40 + 2.2, 2.2, y40 + 4.8, "#c8ccd0", "#555", 3), text(X(1.1), Y(y40 + 3.5) + 4, "USB", 12, bold=True)
            box(19, y40 + 2.4, 20.55, y40 + 4.6, "#fff", "#555", 3), text(X(19.8), Y(y40 + 3.5) + 3, "DEBUG", 9, bold=True)
            box(20.7, y40 + 2.4, 23.6, y40 + 4.6, "none", "#174a2c", 3, 'stroke-dasharray="5 4"')
            text(X(10.5), Y(y40 + 3.2), "U1  Raspberry Pi Pico H, in two 20-pin sockets", 15, c="#fff", bold=True)
            text(X(10.5), Y(y40 + 4), f"pin 1 in {self.pico_pin1}, pin 40 in {self.pico_pin40}", 12, c="#fff")
        for p in range(1, 41):
            h = self.pico_hole(p)
            if self.want[f"U1.{p}"]:
                dot(h, 8, "#fff" if not solder else "#f4e3b0", "#222")
            text(X(h[0]), Y(h[1]) + 3.5, str(p), 8.5, bold=bool(self.want[f"U1.{p}"]), c="#222" if self.want[f"U1.{p}"] or solder else "#dfe")
            if not solder and p in names and self.want[f"U1.{p}"]:
                text(X(h[0]), Y(h[1]) + (-13 if p <= 20 else 19), names[p], 8.5, c="#fff")
        for u in self.use:
            (x, y) = at(self.chip_pin1[u])
            if not solder:
                box(x - .45, y - 3.4, x + 6.45, y + .4, "#333", "#000", 3)
                out.append(f'<path d="M{X(x - .45)},{Y(y - 1.85)} a10,10 0 0 1 0,21" fill="#f3f7ee"/>')
                text(X(x + 3), Y(y - 1.5) + 5, f"{u}  74AHCT125N", 13, c="#fff", bold=True)
            for p in range(1, 15):
                h = self.chip_hole(u, p)
                dot(h, 8, "#fff" if not solder else "#f4e3b0", "#222"), text(X(h[0]), Y(h[1]) + 3.5, str(p), 8.5, bold=True)
            if solder:
                text(X(x + 3), Y(y - 1.5) + 4, u, 13, bold=True, c="#999")
        if not solder:
            box(self.cols + .45, self.jy - .5, self.cols + 1.2, self.jy + 10.5, "#444", "#000", 2)
        for p, (f, _) in PORT.items():
            h = (self.jx, self.jy + p - 1)
            if not solder and p != 2:
                out.append(f'<line x1="{X(self.cols)}" y1="{Y(h[1])}" x2="{X(self.cols + 2.6)}" y2="{Y(h[1])}" stroke="#b89a3c" stroke-width="5"/>')
            dot(h, 8, "#fff" if p != 2 else "#f66", "#222")
            text(X(h[0]), Y(h[1]) + 3.5, str(p) if p != 2 else "X", 8.5, bold=True)
            if not solder:
                text(X(self.cols + 1.4), Y(h[1]) - 4, {1: "MT2", 2: "no pin!", 3: "0 V"}.get(p, f), 10, "start", "#c00" if p == 2 else "#222", True, True)
        upright = len({at(h)[0] for h in self.probe}) == 1
        if not solder:
            xs, ys = zip(*map(at, self.probe))
            box(min(xs) - .5, min(ys) - .5, max(xs) + .5, max(ys) + .5, "#444", "#000", 2)
        for h, (f, _) in self.probe.items():
            dot(at(h), 8, "#fff" if not solder else "#f4e3b0", "#222")
            if not solder:
                said = {"RX": "orange: probe TX, to GP1", "GND": "black: GND", "TX": "yellow: probe RX, to GP0"}[f]
                if upright:
                    text(X(2.7), Y(at(h)[1]) + 4, said, 11, "start", bold=True, halo=True)
                else:
                    text(X(at(h)[0]), Y(at(h)[1]) + 3.5, f, 7.5, bold=True)
        for ref, path in self.place.items():
            (x1, y1_), (x2, y2) = (at(h) for h in path.split())
            mx, my = (X(x1) + X(x2)) / 2, (Y(y1_) + Y(y2)) / 2
            if solder:
                for h in path.split():
                    dot(at(h), 6, "#fff", "#222")
                continue
            out.append(f'<line x1="{X(x1)}" y1="{Y(y1_)}" x2="{X(x2)}" y2="{Y(y2)}" stroke="#888" stroke-width="3"/>')
            dot((x1, y1_), 5, "#666"), dot((x2, y2), 5, "#666")
            if ref[0] == "C":
                out.append(f'<circle cx="{mx}" cy="{my}" r="12" fill="#f2a33a" stroke="#935a0c"/>')
                text(mx, my + 4, ref, 10, bold=True)
            else:
                turn = 0 if y1_ == y2 else -90
                out.append(f'<g transform="translate({mx} {my}) rotate({turn})"><rect x="-38" y="-10" width="76" height="20" rx="6" fill="#e8d3a6" stroke="#8d7443"/>'
                           f'<text y="4" font-size="11.5" font-weight="bold" text-anchor="middle">{ref} {self.parts[ref][0]}</text></g>')
        if solder:
            for net, path in self.bare:
                d = "M" + " L".join(f"{X(x)},{Y(y)}" for x, y in (at(h) for h in path.split()))
                out.append(f'<path d="{d}" fill="none" stroke="{hue(net) if "UART" not in net else "#0a8f8f"}" stroke-width="6" stroke-linejoin="round" stroke-linecap="round" opacity=".8"/>')
            numbers = {h: r.split(".")[1] for h, r in self.pin_at.items() if r[0] in "UJ"}
            for h, n in numbers.items():  # again, above the wires
                if not (r := self.pin_at[h]).startswith("U1") or self.want[r]:
                    dot(h, 8, "#f4e3b0", "#222"), text(X(h[0]), Y(h[1]) + 3.5, n, 8.5, bold=True)
            for net, a, b in self.insulated:
                (x1, y1_), (x2, y2) = at(a), at(b)
                d = f'x1="{X(x1)}" y1="{Y(y1_)}" x2="{X(x2)}" y2="{Y(y2)}"'
                out.append(f'<line {d} stroke="#fff" stroke-width="5"/><line {d} stroke="{hue(net)}" stroke-width="2.6" stroke-dasharray="9 5"/>')
                for h in (at(a), at(b)):
                    out.append(f'<circle cx="{X(h[0])}" cy="{Y(h[1])}" r="9.5" fill="none" stroke="{hue(net)}" stroke-width="3"/>')
                text((X(x1) + X(x2)) / 2, (Y(y1_) + Y(y2)) / 2, f"{net}  {a} to {b}", 11, c=hue(net), bold=True, halo=True)
            for ref, path in self.place.items():  # the legs' names
                for h in path.split():
                    text(X(at(h)[0]), Y(at(h)[1]) - 8, ref, 9, bold=True, halo=True)
        y = Y(self.rows + 1) + 45
        for s in (["X is J1's pin 2, the Sharp's +6 V. Nothing may touch it.", "Numbers are the pins of the Pico, the chips and J1. Pads with a ring and no number are the legs of the part named above them."]
                  if solder else ["J1's pin 2 is the Sharp's +6 V: pull this pin out of the header before soldering.",
                                  f"Trim the board's right edge to at most 1.5 mm beyond column {self.cols}, or the pins don't reach into the Sharp.",
                                  "The dashed box right of the DEBUG socket stays free of tall parts, for the probe's plug. The resistors there are low enough."]):
            text(30, y, s, 12.5, "start", "#c00" if "+6 V" in s else "#333", "+6 V" in s)
            y += 19
        return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" font-family="Helvetica, Arial, sans-serif">'
                f'<rect width="{W}" height="{H}" fill="#fff"/>' + "".join(out) + "</svg>\n")

    def document(self, seen):
        use = self.made_from()
        plain = [i for i in use if use[i] is None]
        bridges = [i for i in plain if len(cells(self.bare[i][1])) == 2]
        wires = [i for i in plain if i not in bridges]
        pico = sorted(int(r[3:]) for refs in seen.values() for r in refs if r[:3] == "U1." and (int(r[3:]) not in PICO_GND or self.pico_hole(int(r[3:])) in self.touched()))
        values = defaultdict(list)
        for r, v in self.parts.items():
            values[v[0]].append(r)
        md = [self.words["title"], "", f"Generated by `{self.script}`; don't edit. The circuit is the breadboard's ([schematic](schematic.svg)), with the same Pico pins, so the same firmware runs. "
              "Two things differ from the breadboard: the chips' gates are used in another order, and each chip has its own 100n. Use only this page for the chips' pins, not `Wiring.md`.", "",
              f"![Parts' side]({self.drawings}-top.svg)", "", f"![Solder side]({self.drawings}-solder.svg)", "",
              "## Why a dot board", "",
              self.words["why"], "",
              f"It doesn't need a cable for each connection either. The parts are placed so that bent legs and bare wires on the solder side make all connections without crossing, except {len(self.insulated)}:", "",
              "| Kind | Pieces |", "|---|---|", f"| legs of resistors and capacitors, bent over | {len(self.bare) - len(plain)} |", f"| solder bridges between neighbouring dots | {len(bridges)} |",
              f"| bare wires | {len(wires)} |", f"| insulated wires | {len(self.insulated)} |", "",
              "## Parts", "", "| Part | Note |", "|---|---|", self.words["board"], "| U1, Raspberry Pi Pico H | not a Pico 2 |",
              "| 2 socket strips, 20 pins | for the Pico. They also lift its USB socket above the board's edge |", "| U2, U3: SN74AHCT125N | in two 14-pin DIP sockets |",
              "| J1: pin header, 11 pins, 90 degrees | to the Sharp |", "| J2: socket strip, 3 pins | to the debug probe's UART |"]
        md += [f"| {len(r)} x {v} | {', '.join(r)} |" for v, r in values.items()]
        md += ["| bare wire, 0.5 to 0.6 mm | tinned copper |", f"| insulated wire | thin, for {len(self.insulated)} pieces |", "",
               "## Hole names", "", self.words["holes"] + " **On the solder side everything is mirrored.**", "",
               "## Build", "",
               "1. " + self.words["trim"],
               "2. **Pull pin 2 out of J1.** It is the Sharp's +6 V and sits next to ground (pin 3). Without the pin, no solder bridge can short the Sharp's batteries.",
               "3. **Check the fit** of the header in the Sharp before soldering it: board flat, parts up, pin 1 towards the Sharp's back edge.",
               "4. **Resistors:** bend all alike, 4 holes (10.16 mm) apart. Solder them, and **don't cut the legs yet**.",
               "5. **C1 and C2,** 2 holes apart. Don't cut their legs either.",
               "6. **DIP sockets,** notch to the left, without the chips. Then the Pico's two socket strips: plug them onto the Pico first, so that they stand straight. "
               f"Of their 40 pins only these need solder: {', '.join(map(str, pico))}. Add 20 and 21 for hold.",
               "7. **J2 and J1.**",
               "8. **Bent legs, solder bridges and bare wires** from the table below, on the solder side. Hold a long wire down with solder at each bend. Then cut the legs that are left.",
               f"9. **The {len(self.insulated)} insulated wires,** last, on the solder side, across everything else.", "",
               "| Part | Holes |", "|---|---|", f"| U1, Pico | pin 1 in {self.pico_pin1}, pin 40 in {self.pico_pin40}, USB to the left |"]
        md += [f"| {u} | pin 1 in {h}, pin 14 in {name(*self.chip_hole(u, 14))}, notch to the left |" for u, h in self.chip_pin1.items()]
        md += [f"| J1 | pin 1 in {self.j1_pin1}, pin 11 in {name(self.jx, self.jy + 10)}; {name(*self.pin2)} stays empty |", f"| J2 | {', '.join(self.probe)} |", "",
               "| Part | Value | From | To |", "|---|---|---|---|"]
        md += [f"| {r} | {self.parts[r][0]} | {' | '.join(p.split())} |" for r, p in self.place.items()]
        md += ["", f"### Solder side: {len(self.bare)} bare connections", "", "Each runs straight from hole to hole. Solder it to every pin it passes.", "", "| Net | Path | Made from |", "|---|---|---|"]
        for i in sorted(use, key=lambda i: (use[i] is None, i not in bridges, i)):
            net, path = self.bare[i]
            md.append(f"| `{net}` | {' – '.join(path.split())} | {'leg of ' + use[i].split('.')[0] if use[i] else 'solder bridge' if i in bridges else 'bare wire'} |")
        md += ["", "### Insulated wires", "", "| Net | From | To |", "|---|---|---|"] + [f"| `{n}` | {a} | {b} |" for n, a, b in self.insulated]
        md += ["", "## The debug probe", "",
               "Its SWD cable plugs into the DEBUG socket on the Pico, which points to the right, towards the chips. " + self.words["debug"] + " "
               "Its UART cable (the one with 0.1 inch pins) goes into J2:", "", "| J2 | Probe's wire | Pico |", "|---|---|---|",
               *(f"| {h}, {side} | {wire} |" for h, side, wire in zip(self.probe, self.words["probe"], ("orange, the probe's TX | GP1, RX", "black, ground | pin 3", "yellow, the probe's RX | GP0, TX"))), "",
               "## Check before the Sharp comes near", "",
               "With a meter, chips out, the Pico plugged in but USB not connected:", "",
               f"- J1 pin 3 has contact with the Pico's ground. The Pico must be in: it joins the board's ground wires.",
               f"- +5 V ({name(*self.chip_hole('U2', 14))}), 3.3 V ({self.place['R13'].split()[0]}) and ground ({self.place['C1'].split()[1]}) have no contact with each other.",
               f"- {name(*self.pin2)}, the hole of pin 2, has no contact with anything.",
               "- No pin of J1 has contact with the one next to it.", "",
               "Then USB without the chips: 5 V between pins 14 and 7 of both sockets. Unplug, put the chips in, and go through the "
               "[bring-up firmware](../firmware/bringup/README.md), first without the Sharp. The measuring wires to GP26 and GP27 aren't on this board, so its two analog values mean nothing here.", "",
               "Limits are the breadboard's: don't connect a Sharp with more than 6.0 V between pins 3 and 2, and don't leave the board on the Sharp without USB for long.", "",
               "## Chips, pin by pin", "", f"To measure with. The spare gates are {self.words['spare']}.", "", "| Pin | U2 | U3 |", "|---|---|---|"]
        found = {r: n for n, refs in seen.items() for r in refs}
        md += [f"| {p} | " + " | ".join(f"`{found[f'{u}.{p}']}`" if f"{u}.{p}" in found else "open" for u in self.use) + " |" for p in range(1, 15)]
        return "\n".join(md) + "\n"

    def touched(self):
        return {h for _, path in self.bare for h in cells(path)} | {at(h) for _, *ends in self.insulated for h in ends}

    def write(self):
        check()
        seen = self.verify()
        (HERE / f"{self.drawings}-top.svg").write_text(self.drawing(False))
        (HERE / f"{self.drawings}-solder.svg").write_text(self.drawing(True))
        (HERE / self.doc).write_text(self.document(seen))
        print(f"{self.doc}: {len(seen)} nets, {len(self.bare)} bare connections, {len(self.insulated)} insulated wires, all checks passed")
