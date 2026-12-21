"""The circuit of schematic.py on a 7 x 9 cm dot board: placement and wires, checked against the netlist, then written
as perfboard-top.svg, perfboard-solder.svg and Perfboard.md.

Same parts and Pico pins as the breadboard, so the same firmware. Two differences: the chips' gates are used in another
order, which saves crossings, and each chip has its own 100n.

Run:  uv run --no-project hardware/perfboard.py      (no dependencies)
Change the design here, never in the three generated files.
"""
import string
from collections import defaultdict
from html import escape
from pathlib import Path

from schematic import DATA, GATES, GPIO, HIGH_MIN, PICO_GND, PORT, check, hue, parts as breadboard_parts

HERE = Path(__file__).parent

# --- The design -------------------------------------------------------------------------
# A hole is row and column, seen from the parts' side: A1 is top left, Z31 bottom right.
COLS, ROWS = 31, 26
PICO_PIN1, PICO_PIN40 = "T1", "M1"       # USB to the left
J1_PIN1 = "I31"                          # pins downwards; pin 2 is pulled out
CHIP_PIN1 = {"U2": "I11", "U3": "Y19"}   # notch to the left
USE = {"U2": ["DIN", "DOUT", "IO1", None], "U3": [None, "ACK", "IO2", "XIN"]}  # what each gate drives; None: spare
PROBE = {"V2": ("RX", "UART_RX"), "W2": ("GND", "GND"), "X2": ("TX", "UART_TX")}  # named after the Pico's pins
PLACE = {
    "R1": "L30 H30", "R2": "O30 O26", "R3": "E20 E16", "R4": "U25 Q25", "R5": "K19 K15", "R6": "J13 J9", "R7": "J27 N27",
    "R8": "V30 R30", "R9": "I26 M26", "R10": "P26 P30", "R11": "W29 S29", "R12": "W28 S28", "R13": "K5 G5", "R14": "H28 L28",
    "R15": "O25 K25", "R16": "L16 L20", "R17": "U24 U20", "R18": "J14 J18", "R19": "K12 K8", "C1": "F8 H8", "C2": "W18 U18",
}
# Bare wires on the solder side: from hole to hole, straight between the holes named. None may touch another net.
BARE = [
    ("GND", "K31 K25 L25 L18 J18 J17 I17"), ("GND", "L18 M18"), ("GND", "L28 L25"), ("GND", "H8 M8"),
    ("GND", "T18 U18 U20 X20 X25 Y25"), ("GND", "Y20 X20"), ("GND", "Y22 X22"), ("GND", "W2 W3 T3"),
    ("+5V", "M1 F1 F13"), ("+5V", "W18 W19"), ("+5V", "Y19 V19"), ("+3V3", "K5 M5"),
    ("nOE_DATA", "F15 H15 H11 G11 G7 R7 R23 V23"), ("nOE_DATA", "G5 G7"), ("nOE_DATA", "I11 H11"), ("nOE_DATA", "I14 H14"),
    ("S_BUSY", "L30 L31"), ("S_DOUT", "M26 M31"), ("S_XIN", "S28 N28 N31"), ("S_XOUT", "O30 O31"), ("S_DIN", "P30 P31"),
    ("S_ACK", "S29 Q29 Q31"), ("S_IO2", "R30 R31"), ("S_IO1", "N27 T27 T31 S31"),
    ("B_IO1", "F17 F27 J27"), ("B_IO1", "E20 F20"), ("B_IO2", "U25 V25 V30"), ("B_DOUT", "I16 H16 H19 I19 I26"),
    ("B_DOUT", "K19 I19"), ("B_DIN", "J13 I13"), ("B_ACK", "W29 Z29 Z24 Y24"), ("B_XIN", "W28 W22 V22"),
    ("A_IO1", "L16 M16"), ("A_IO1", "E16 F16"), ("A_IO2", "M15 Q15 Q24 V24"), ("A_IO2", "Q25 Q24"),
    ("A_DOUT", "M14 K14 K15 I15"), ("A_DOUT", "J14 K14"), ("A_DIN", "M12 J12 J9"), ("A_DIN", "I12 J12"),
    ("BUSY_IN", "H30 H28"), ("XOUT_IN", "M17 O17 O26"), ("ACK_OUT", "T16 Z16 Z23 Y23"), ("XIN_OUT", "T17 S17 S21 V21"),
    ("UART_TX", "X2 X1 T1"), ("UART_RX", "V2 T2"),
]
INSULATED = [("+5V", "F13", "V19"), ("BUSY_IN", "T19", "H28"), ("A_IO1", "M16", "F16"), ("B_DIN", "J13", "P26")]

parts = {k: v for k, v in breadboard_parts.items()}
parts["C1"], parts["C2"] = ("100n", "+5V", "GND", "at U2"), ("100n", "+5V", "GND", "at U3")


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


def pico_hole(p):
    (x, y), (x2, y2) = at(PICO_PIN1), at(PICO_PIN40)
    return (x + p - 1, y) if p <= 20 else (x2 + 40 - p, y2)


def chip_hole(u, p):
    x, y = at(CHIP_PIN1[u])
    return (x + p - 1, y) if p <= 7 else (x + 14 - p, y - 3)


# --- Pins: where each one sits, and the net it must be on ---------------------------------
pin_at, want = {}, {}


def pin(ref, hole, net):
    x, y = hole
    assert 1 <= x <= COLS and 1 <= y <= ROWS and (x not in (1, COLS) or y not in (1, ROWS)), f"{ref} in {hole}"
    assert hole not in pin_at, f"{ref} and {pin_at[hole]} in {name(*hole)}"
    pin_at[hole], want[ref] = ref, net


pico_net = dict(GPIO.values()) | {1: "UART_TX", 2: "UART_RX", 36: "+3V3", 40: "+5V"} | {p: "GND" for p in PICO_GND}
for p in range(1, 41):
    pin(f"U1.{p}", pico_hole(p), pico_net.get(p))
jx, jy = at(J1_PIN1)
for p, (_, net) in PORT.items():
    if p != 2:
        pin(f"J1.{p}", (jx, jy + p - 1), net)
PIN2 = (jx, jy + 1)
for u, gates in USE.items():
    pin(f"{u}.7", chip_hole(u, 7), "GND"), pin(f"{u}.14", chip_hole(u, 14), "+5V")
    for (oe, a, y), n in zip(GATES, gates):
        pin(f"{u}.{oe}", chip_hole(u, oe), "nOE_DATA" if n in DATA else "GND" if n else "supply")
        pin(f"{u}.{a}", chip_hole(u, a), f"A_{n}" if n in DATA else f"{n}_OUT" if n else "supply")
        pin(f"{u}.{y}", chip_hole(u, y), f"B_{n}" if n else None)
for h, (f, net) in PROBE.items():
    pin(f"J2.{f}", at(h), net)
for ref, path in PLACE.items():
    h1, h2 = path.split()
    pin(f"{ref}.1", at(h1), parts[ref][1]), pin(f"{ref}.2", at(h2), parts[ref][2])


def verify():
    assert set(PLACE) == set(parts)
    assert sorted(n for g in USE.values() for n in g if n) == sorted(["IO1", "IO2", "DOUT", "DIN", "ACK", "XIN"])
    # Bodies: every hole under a part belongs to it alone
    body = {}

    def cover(ref, holes):
        for h in holes:
            assert h not in body, f"{ref} and {body[h]} overlap in {name(*h)}"
            body[h] = ref
    y1, y40 = at(PICO_PIN1)[1], at(PICO_PIN40)[1]
    assert y1 - y40 == 7
    cover("U1", [(x, y) for x in range(1, 21) for y in range(y40, y1 + 1)])
    for u in USE:
        x, y = at(CHIP_PIN1[u])
        cover(u, [(x + i, y - j) for i in range(7) for j in range(4)])
        assert y < y40 or y - 3 > y1, f"{u} is in the way of the debug cable"
    cover("J1", [(jx, jy + i) for i in range(11)])
    cover("J2", [at(h) for h in PROBE])
    assert all(at(h)[1] > y1 + 1 for h in PROBE), "the Pico is in the way of the probe's plug"
    for ref, path in PLACE.items():
        assert len(cells(path)) == (5 if ref[0] == "R" else 3), f"{ref}: all resistors are bent alike"
        cover(ref, cells(path))
    # Bare wires: two nets never share a hole
    owner = {h: want[r] for h, r in pin_at.items()} | {PIN2: "the Sharp's +6 V"}
    up = {}

    def root(x):
        while up.setdefault(x, x) != x:
            x = up[x]
        return x
    for net, path in BARE:
        holes = cells(path)
        for h in holes:
            ok = owner.get(h, net) == net or owner[h] == "supply" and net in ("GND", "+5V")
            assert ok, f"{net} touches {owner[h]} in {name(*h)}"
            owner[h] = net
        for a in holes[1:]:
            assert root(a) != root(holes[0]), f"needless wire {net} {path}"
            up[root(a)] = root(holes[0])
    for net, a, b in INSULATED:
        assert root(at(a)) != root(at(b)), f"needless wire {net}"
        up[root(at(a))] = root(at(b))
    for p in PICO_GND[1:]:  # connected to each other on the Pico
        up[root(pico_hole(p))] = root(pico_hole(PICO_GND[0]))
    # What is connected, against what must be
    groups = defaultdict(set)
    for h, ref in pin_at.items():
        groups[root(h)].add(ref)
    seen = {}
    for refs in groups.values():
        on = {want[r] for r in refs} - {"supply"}
        assert len(on) == 1, f"connected: {sorted(refs)}"
        net = on.pop()
        if net is None:
            assert len(refs) == 1, f"must be open: {sorted(refs)}"
            continue
        assert net not in seen, f"{net} is in two pieces: {sorted(refs)} and {sorted(seen[net])}"
        assert len(refs) > 1, f"{net} goes nowhere"
        seen[net] = refs
    return seen


# --- How each bare wire is made -----------------------------------------------------------
def made_from():
    """Wire number -> the part whose leg is long enough to be the wire, or None."""
    free, use = {r for r in want if r[0] in "RC"}, {}
    for i in sorted(range(len(BARE)), key=lambda i: -len(cells(BARE[i][1]))):
        path = cells(BARE[i][1])
        legs = [pin_at[h] for h in (path[0], path[-1]) if pin_at.get(h) in free]
        legs = [r for r in legs if len(path) - 1 <= (8 if r[0] == "R" else 3)]
        use[i] = legs[0] if legs else None
        free -= set(legs[:1])
    return use


# --- Drawing ------------------------------------------------------------------------------
P, LEFT, TOP = 30, 70, 105


def drawing(solder):
    out = []
    X = lambda x: LEFT + ((COLS + 1 - x) if solder else x) * P
    Y = lambda y: TOP + y * P
    W, H = LEFT + (COLS + 1) * P + (80 if solder else 110), TOP + (ROWS + 1) * P + 110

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
    text(30, 56, "MIRRORED: the Pico is at the right here. Thick lines: bare wires and bent legs. Dashed: the 4 insulated wires. Wires join only at a common dot."
         if solder else "Pico with USB to the left, the Sharp to the right. Hole names: row letter, then column number.", 12.5, "start", "#c00" if solder else "#555", solder)
    text(30, 75, "Generated by perfboard.py and checked against the netlist.", 12.5, "start", "#555")
    box(.1, .1, COLS + .7, ROWS + .9, "#f3f7ee", "#8aa07a", 6)
    for x in range(1, COLS + 1):
        for y in (-.15, ROWS + 1.35):
            text(X(x), Y(y), str(x), 10.5, c="#555", bold=x % 5 == 0)
    for y in range(1, ROWS + 1):
        for x in (X(-.3), X(COLS + (1.2 if not solder else 1.1))):
            if not solder and x > X(COLS) and jy <= y <= jy + 10:
                continue  # the header is there
            text(x, Y(y) + 4, string.ascii_uppercase[y - 1], 10.5, c="#555")
    for x in range(1, COLS + 1):
        for y in range(1, ROWS + 1):
            if x not in (1, COLS) or y not in (1, ROWS):
                dot((x, y), 4.5, "#e3cf9a", "#c9b274")
    y40, y1 = at(PICO_PIN40)[1], at(PICO_PIN1)[1]
    names = {p: f"GP{g}" for g, (p, _) in GPIO.items()} | {p: "GND" for p in PICO_GND} | {1: "GP0", 2: "GP1", 36: "3V3", 40: "VBUS"}
    if not solder:
        box(.45, y40 - .6, 20.55, y1 + .6, "#2f7d4f", "#174a2c", 6)
        box(-.05, 15.2, 2.2, 17.8, "#c8ccd0", "#555", 3), text(X(1.1), Y(16.5) + 4, "USB", 12, bold=True)
        box(19, 15.4, 20.55, 17.6, "#fff", "#555", 3), text(X(19.8), Y(16.5) + 3, "DEBUG", 9, bold=True)
        box(20.7, 15.4, 23.6, 17.6, "none", "#174a2c", 3, 'stroke-dasharray="5 4"')
        text(X(10.5), Y(16.2), "U1  Raspberry Pi Pico H, in two 20-pin sockets", 15, c="#fff", bold=True)
        text(X(10.5), Y(17), "pin 1 in T1, pin 40 in M1", 12, c="#fff")
    for p in range(1, 41):
        h = pico_hole(p)
        if want[f"U1.{p}"]:
            dot(h, 8, "#fff" if not solder else "#f4e3b0", "#222")
        text(X(h[0]), Y(h[1]) + 3.5, str(p), 8.5, bold=bool(want[f"U1.{p}"]), c="#222" if want[f"U1.{p}"] or solder else "#dfe")
        if not solder and p in names and want[f"U1.{p}"]:
            text(X(h[0]), Y(h[1]) + (-13 if p <= 20 else 19), names[p], 8.5, c="#fff")
    for u in USE:
        (x, y) = at(CHIP_PIN1[u])
        if not solder:
            box(x - .45, y - 3.4, x + 6.45, y + .4, "#333", "#000", 3)
            out.append(f'<path d="M{X(x - .45)},{Y(y - 1.85)} a10,10 0 0 1 0,21" fill="#f3f7ee"/>')
            text(X(x + 3), Y(y - 1.5) + 5, f"{u}  74AHCT125N", 13, c="#fff", bold=True)
        for p in range(1, 15):
            h = chip_hole(u, p)
            dot(h, 8, "#fff" if not solder else "#f4e3b0", "#222"), text(X(h[0]), Y(h[1]) + 3.5, str(p), 8.5, bold=True)
        if solder:
            text(X(x + 3), Y(y - 1.5) + 4, u, 13, bold=True, c="#999")
    if not solder:
        box(COLS + .45, jy - .5, COLS + 1.2, jy + 10.5, "#444", "#000", 2)
    for p, (f, _) in PORT.items():
        h = (jx, jy + p - 1)
        if not solder and p != 2:
            out.append(f'<line x1="{X(COLS)}" y1="{Y(h[1])}" x2="{X(COLS + 2.6)}" y2="{Y(h[1])}" stroke="#b89a3c" stroke-width="5"/>')
        dot(h, 8, "#fff" if p != 2 else "#f66", "#222")
        text(X(h[0]), Y(h[1]) + 3.5, str(p) if p != 2 else "X", 8.5, bold=True)
        if not solder:
            text(X(COLS + 1.4), Y(h[1]) - 4, {1: "MT2", 2: "no pin!", 3: "0 V"}.get(p, f), 10, "start", "#c00" if p == 2 else "#222", True, True)
    if not solder:
        box(1.5, at("V2")[1] - .5, 2.5, at("X2")[1] + .5, "#444", "#000", 2)
    for h, (f, _) in PROBE.items():
        dot(at(h), 8, "#fff" if not solder else "#f4e3b0", "#222")
        if not solder:
            text(X(2.7), Y(at(h)[1]) + 4, {"RX": "orange: probe TX, to GP1", "GND": "black: GND", "TX": "yellow: probe RX, to GP0"}[f], 11, "start", bold=True, halo=True)
    for ref, path in PLACE.items():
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
                       f'<text y="4" font-size="11.5" font-weight="bold" text-anchor="middle">{ref} {parts[ref][0]}</text></g>')
    if solder:
        for net, path in BARE:
            d = "M" + " L".join(f"{X(x)},{Y(y)}" for x, y in (at(h) for h in path.split()))
            out.append(f'<path d="{d}" fill="none" stroke="{hue(net) if "UART" not in net else "#0a8f8f"}" stroke-width="6" stroke-linejoin="round" stroke-linecap="round" opacity=".8"/>')
        numbers = {h: r.split(".")[1] for h, r in pin_at.items() if r[0] in "UJ"}
        for h, n in numbers.items():  # again, above the wires
            if not (r := pin_at[h]).startswith("U1") or want[r]:
                dot(h, 8, "#f4e3b0", "#222"), text(X(h[0]), Y(h[1]) + 3.5, n, 8.5, bold=True)
        for net, a, b in INSULATED:
            (x1, y1_), (x2, y2) = at(a), at(b)
            d = f'x1="{X(x1)}" y1="{Y(y1_)}" x2="{X(x2)}" y2="{Y(y2)}"'
            out.append(f'<line {d} stroke="#fff" stroke-width="5"/><line {d} stroke="{hue(net)}" stroke-width="2.6" stroke-dasharray="9 5"/>')
            for h in (at(a), at(b)):
                out.append(f'<circle cx="{X(h[0])}" cy="{Y(h[1])}" r="9.5" fill="none" stroke="{hue(net)}" stroke-width="3"/>')
            text((X(x1) + X(x2)) / 2, (Y(y1_) + Y(y2)) / 2, f"{net}  {a} to {b}", 11, c=hue(net), bold=True, halo=True)
        for ref, path in PLACE.items():  # the legs' names
            for h in path.split():
                text(X(at(h)[0]), Y(at(h)[1]) - 8, ref, 9, bold=True, halo=True)
    y = Y(ROWS + 1) + 45
    for s in (["X is J1's pin 2, the Sharp's +6 V. Nothing may touch it.", "Numbers are the pins of the Pico, the chips and J1. Pads with a ring and no number are the legs of the part named above them."]
              if solder else ["J1's pin 2 is the Sharp's +6 V: pull this pin out of the header before soldering.",
                              "Trim the board's right edge to at most 1.5 mm beyond column 31, or the pins don't reach into the Sharp.",
                              "The dashed box right of the DEBUG socket stays free of tall parts, for the probe's plug. The resistors there are low enough."]):
        text(30, y, s, 12.5, "start", "#c00" if "+6 V" in s else "#333", "+6 V" in s)
        y += 19
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" font-family="Helvetica, Arial, sans-serif">'
            f'<rect width="{W}" height="{H}" fill="#fff"/>' + "".join(out) + "</svg>\n")


def document(seen):
    use = made_from()
    plain = [i for i in use if use[i] is None]
    bridges = [i for i in plain if len(cells(BARE[i][1])) == 2]
    wires = [i for i in plain if i not in bridges]
    pico = sorted(int(r[3:]) for refs in seen.values() for r in refs if r[:3] == "U1." and (int(r[3:]) not in PICO_GND or pico_hole(int(r[3:])) in touched()))
    values = defaultdict(list)
    for r, v in parts.items():
        values[v[0]].append(r)
    md = ["# Build on a dot board", "", "Generated by `perfboard.py`; don't edit. The circuit is the breadboard's ([schematic](schematic.svg)), with the same Pico pins, so the same firmware runs. "
          "Two things differ from the breadboard: the chips' gates are used in another order, and each chip has its own 100n. Use only this page for the chips' pins, not `Wiring.md`.", "",
          "![Parts' side](perfboard-top.svg)", "", "![Solder side](perfboard-solder.svg)", "",
          "## Why a dot board", "",
          "**Take a board with single dots, 7 x 9 cm, 26 x 31 holes, 2.54 mm pitch, plated through if possible.** A board with copper rows doesn't fit this shape: "
          "the Pico's pins run from left to right and the port's 11 pins from top to bottom, so rows in either direction short one of the two. "
          "On a solder-in breadboard, a column of header pins even joins five lines of the Sharp.", "",
          f"It doesn't need a cable for each connection either. The parts are placed so that bent legs and bare wires on the solder side make all connections without crossing, except {len(INSULATED)}:", "",
          "| Kind | Pieces |", "|---|---|", f"| legs of resistors and capacitors, bent over | {len(BARE) - len(plain)} |", f"| solder bridges between neighbouring dots | {len(bridges)} |",
          f"| bare wires | {len(wires)} |", f"| insulated wires | {len(INSULATED)} |", "",
          "## Parts", "", "| Part | Note |", "|---|---|", "| dot board, 7 x 9 cm | 26 rows, 31 columns |", "| U1, Raspberry Pi Pico H | not a Pico 2 |",
          "| 2 socket strips, 20 pins | for the Pico. They also lift its USB socket above the board's edge |", "| U2, U3: SN74AHCT125N | in two 14-pin DIP sockets |",
          "| J1: pin header, 11 pins, 90 degrees | to the Sharp |", "| J2: socket strip, 3 pins | to the debug probe's UART |"]
    md += [f"| {len(r)} x {v} | {', '.join(r)} |" for v, r in values.items()]
    md += ["| bare wire, 0.5 to 0.6 mm | tinned copper |", "| insulated wire | thin, for 4 pieces |", "",
           "## Hole names", "", "Seen from the parts' side, with the Pico at the left: rows A to Z from top to bottom, columns 1 to 31 from left to right. `F13` is row F, column 13. "
           "What is printed on your board may differ, so mark A1 and the columns 10, 20 and 30 on both sides. **On the solder side everything is mirrored.**", "",
           "## Build", "",
           "1. **Trim the right edge** to at most 1.5 mm beyond column 31. 31 holes take 76 mm of the 90 mm, so about 7 mm of bare edge is left on each side, and the header's pins would hardly reach past it.",
           "2. **Pull pin 2 out of J1.** It is the Sharp's +6 V and sits next to ground (pin 3). Without the pin, no solder bridge can short the Sharp's batteries.",
           "3. **Check the fit** of the header in the Sharp before soldering it: board flat, parts up, pin 1 towards the Sharp's back edge.",
           "4. **Resistors:** bend all alike, 4 holes (10.16 mm) apart. Solder them, and **don't cut the legs yet**.",
           "5. **C1 and C2,** 2 holes apart. Don't cut their legs either.",
           "6. **DIP sockets,** notch to the left, without the chips. Then the Pico's two socket strips: plug them onto the Pico first, so that they stand straight. "
           f"Of their 40 pins only these need solder: {', '.join(map(str, pico))}. Add 20 and 21 for hold.",
           "7. **J2 and J1.**",
           "8. **Bent legs, solder bridges and bare wires** from the table below, on the solder side. Hold a long wire down with solder at each bend. Then cut the legs that are left.",
           "9. **The 4 insulated wires,** last, on the solder side, across everything else.", "",
           "| Part | Holes |", "|---|---|", f"| U1, Pico | pin 1 in {PICO_PIN1}, pin 40 in {PICO_PIN40}, USB to the left |"]
    md += [f"| {u} | pin 1 in {h}, pin 14 in {name(*chip_hole(u, 14))}, notch to the left |" for u, h in CHIP_PIN1.items()]
    md += [f"| J1 | pin 1 in {J1_PIN1}, pin 11 in {name(jx, jy + 10)}; {name(*PIN2)} stays empty |", "| J2 | V2, W2, X2 |", "",
           "| Part | Value | From | To |", "|---|---|---|---|"]
    md += [f"| {r} | {parts[r][0]} | {' | '.join(p.split())} |" for r, p in PLACE.items()]
    md += ["", f"### Solder side: {len(BARE)} bare connections", "", "Each runs straight from hole to hole. Solder it to every pin it passes.", "", "| Net | Path | Made from |", "|---|---|---|"]
    for i in sorted(use, key=lambda i: (use[i] is None, i not in bridges, i)):
        net, path = BARE[i]
        md.append(f"| `{net}` | {' – '.join(path.split())} | {'leg of ' + use[i].split('.')[0] if use[i] else 'solder bridge' if i in bridges else 'bare wire'} |")
    md += ["", "### Insulated wires", "", "| Net | From | To |", "|---|---|---|"] + [f"| `{n}` | {a} | {b} |" for n, a, b in INSULATED]
    md += ["", "## The debug probe", "",
           "Its SWD cable plugs into the DEBUG socket on the Pico, which points to the right, towards the chips. The space beside it is free of tall parts. "
           "Its UART cable (the one with 0.1 inch pins) goes into J2:", "", "| J2 | Probe's wire | Pico |", "|---|---|---|",
           "| V2, top | orange, the probe's TX | GP1, RX |", "| W2, middle | black, ground | pin 3 |", "| X2, bottom | yellow, the probe's RX | GP0, TX |", "",
           "## Check before the Sharp comes near", "",
           "With a meter, chips out, the Pico plugged in but USB not connected:", "",
           f"- J1 pin 3 has contact with the Pico's ground. The Pico must be in: it joins the board's ground wires.",
           f"- +5 V ({name(*chip_hole('U2', 14))}), 3.3 V (K5) and ground (H8) have no contact with each other.",
           f"- {name(*PIN2)}, the hole of pin 2, has no contact with anything.",
           "- No pin of J1 has contact with the one next to it.", "",
           "Then USB without the chips: 5 V between pins 14 and 7 of both sockets. Unplug, put the chips in, and go through the "
           "[bring-up firmware](../firmware/bringup/README.md), first without the Sharp. The measuring wires to GP26 and GP27 aren't on this board, so its two analog values mean nothing here.", "",
           "Limits are the breadboard's: don't connect a Sharp with more than 6.0 V between pins 3 and 2, and don't leave the board on the Sharp without USB for long.", "",
           "## Chips, pin by pin", "", "To measure with. `supply` inputs belong to spare gates.", "", "| Pin | U2 | U3 |", "|---|---|---|"]
    found = {r: n for n, refs in seen.items() for r in refs}
    md += [f"| {p} | " + " | ".join(f"`{found[f'{u}.{p}']}`" if f"{u}.{p}" in found else "open" for u in USE) + " |" for p in range(1, 15)]
    return "\n".join(md).replace("`supply` inputs belong to spare gates", "The spare gates are U2's pins 11 to 13 and U3's pins 1 to 3") + "\n"


def touched():
    return {h for _, path in BARE for h in cells(path)} | {at(h) for _, *ends in INSULATED for h in ends}


if __name__ == "__main__":
    check()
    seen = verify()
    (HERE / "perfboard-top.svg").write_text(drawing(False))
    (HERE / "perfboard-solder.svg").write_text(drawing(True))
    (HERE / "Perfboard.md").write_text(document(seen))
    print(f"{len(seen)} nets, {len(BARE)} bare connections, {len(INSULATED)} insulated wires, all checks passed")
