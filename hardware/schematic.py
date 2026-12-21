"""The breadboard prototype: one netlist, checked, then written as schematic.svg,
breadboard.svg and Wiring.md.

A Raspberry Pi Pico H (RP2040) and two SN74AHCT125N. The layout aims at the fewest pieces to plug in: each data line
uses one Pico pin both ways, and resistors double as wires.

Run:  uv run --no-project hardware/schematic.py      (no dependencies)
Then the PDF:  rsvg-convert -f pdf -o hardware/schematic.pdf hardware/schematic.svg
Change the design here, never in the generated files.
"""
import math
from collections import defaultdict
from html import escape
from pathlib import Path

HERE = Path(__file__).parent

# --- The design -------------------------------------------------------------------------
# Sharp 11-pin port: pin -> (Sharp's name, net). Sharp's "GND" (pin 2) is the POSITIVE rail.
PORT = {
    1: ("MT2", None), 2: ("GND = +6 V !", None), 3: ("VGG = 0 V", "GND"),
    4: ("BUSY", "S_BUSY"), 5: ("DOUT", "S_DOUT"), 6: ("XIN", "S_XIN"), 7: ("XOUT", "S_XOUT"),
    8: ("DIN", "S_DIN"), 9: ("ACK", "S_ACK"), 10: ("IO2", "S_IO2"), 11: ("IO1", "S_IO1"),
}
# Pico: GPIO -> (header pin, net). A_... is a data line's pin: it drives the buffer, or reads the line through 22k.
# GP15 stays free: the USB fix for the RP2040's steppings B0 and B1 (erratum E5) takes it over for a moment.
GPIO = {
    12: (16, "ACK_OUT"), 13: (17, "XIN_OUT"), 14: (19, "BUSY_IN"), 18: (24, "XOUT_IN"),
    19: (25, "A_IO1"), 20: (26, "A_IO2"), 21: (27, "A_DOUT"), 22: (29, "A_DIN"), 28: (34, "nOE_DATA"),
}
PICO_GND = (3, 8, 13, 18, 23, 28, 33, 38)  # connected to each other on the Pico
PICO_POWER = {36: ("3V3(OUT)", "+3V3"), 40: ("VBUS", "+5V")} | {p: ("GND", "GND") for p in PICO_GND}
# Kept free: GPIO -> (header pin, use)
RESERVED = {0: (1, "debug UART TX"), 1: (2, "debug UART RX"), 2: (4, "SD SCK"), 3: (5, "SD MOSI"), 4: (6, "SD MISO"),
            5: (7, "SD CS"), 6: (9, "clock chip SDA"), 7: (10, "clock chip SCL"), 8: (11, "SD card detect"),
            9: (12, "recorder remote relay"), 10: (14, "free"), 11: (15, "free"),
            15: (20, "leave free: the USB fix for steppings B0 and B1 uses it"), 16: (21, "free"), 17: (22, "free"),
            26: (31, "audio in"), 27: (32, "audio out")}
INPUTS = ["BUSY", "XOUT", "IO1", "IO2", "DOUT", "DIN"]
DATA = INPUTS[2:]
OUTPUTS = ["IO1", "IO2", "DOUT", "DIN", "ACK", "XIN"]
GATES = [(1, 2, 3), (4, 5, 6), (10, 9, 8), (13, 12, 11)]  # OE, A, Y of a 74x125; 7 GND, 14 VCC
USE = {"U2": ["ACK", "DIN", "IO2", "IO1"], "U3": [None, "XIN", "DOUT", None]}  # what each gate drives; None: spare
TITLE = {"U2": "ACK, DIN, IO2, IO1", "U3": "XIN, DOUT; two gates spare"}
R_IN, R_OUT, R_DOWN, TOLERANCE = 22e3, 2.2e3, 33e3, .05  # R_IN and R_DOWN: an input's divider; the Pico's own pull-down is off
HIGH_MIN = 3.8  # V: a PC-1403's DOUT during a select, measured 2026-12-20
# The resistor set at hand, value -> pieces. check() fails if the design needs anything else.
RESISTOR_SET = {"1": 15, "10": 15, "47": 30, "100": 15, "150": 15, "220": 15, "330": 15, "470": 15, "1k": 30, "1k5": 15,
                "2k2": 30, "4k7": 30, "10k": 30, "22k": 15, "33k": 15, "47k": 15, "100k": 30, "220k": 15, "470k": 15, "1M": 15}

chips, parts = {}, {}
for u, gates in USE.items():
    pins = {7: ("GND", "GND"), 14: ("VCC", "+5V")}
    for i, ((oe, a, y), n) in enumerate(zip(GATES, gates), 1):
        idle = "GND" if oe < 7 else "+5V"  # a spare gate's inputs go to whichever supply is on their side of the chip
        pins[oe] = (f"{i}OE (low)", "nOE_DATA" if n in DATA else "GND" if n else idle)
        pins[a] = (f"{i}A", f"A_{n}" if n in DATA else f"{n}_OUT" if n else idle)
        pins[y] = (f"{i}Y", f"B_{n}" if n else None)
    chips[u] = pins
for i, n in enumerate(INPUTS, 1):
    if n in DATA:
        parts[f"R{i}"] = ("22k", f"B_{n}", f"A_{n}", f"{n}, input")
    else:
        parts[f"R{i}"] = ("22k", f"S_{n}", f"{n}_IN", f"{n}, input")
for i, n in enumerate(OUTPUTS, 7):
    parts[f"R{i}"] = ("2k2", f"B_{n}", f"S_{n}", f"{n}, series")
parts["R13"] = ("10k", "+3V3", "nOE_DATA", "data lines released until the firmware runs")
for i, n in enumerate(INPUTS, 14):
    parts[f"R{i}"] = ("33k", f"A_{n}" if n in DATA else f"{n}_IN", "GND", f"{n}, to ground")
parts["C1"] = ("100n", "+5V", "GND", "at U3 and the Pico")
parts = dict(sorted(parts.items(), key=lambda r: (r[0][0] != "R", int(r[0][1:]))))

nets = defaultdict(list)
for p, (_, n) in PORT.items():
    nets[n].append(f"J1.{p}")
for p, n in [(p, n) for p, n in GPIO.values()] + [(p, n) for p, (_, n) in PICO_POWER.items()]:
    nets[n].append(f"U1.{p}")
for u, pins in chips.items():
    assert sorted(pins) == list(range(1, 15)), u
    for p in sorted(pins):
        nets[pins[p][1]].append(f"{u}.{p}")
for r, (_, a, b, _) in parts.items():
    nets[a].append(f"{r}.1")
    nets[b].append(f"{r}.2")
open_pins = nets.pop(None)


def check():
    used = [p for p, _ in GPIO.values()] + list(PICO_POWER) + [p for p, _ in RESERVED.values()]
    assert len(set(used)) == len(used), "a Pico pin is used twice"
    assert 15 not in GPIO, "GP15 belongs to the USB fix"
    order = [p for p in range(1, 30) if p not in PICO_GND]  # GP0 to GP22
    for g, p in [(g, v[0]) for g, v in {**GPIO, **RESERVED}.items() if g <= 22]:
        assert order[g] == p, f"GP{g} is pin {order[g]}, not {p}"
    assert PORT[2][1] is None, "pin 2 is the Sharp's positive rail"
    # nibble order: IO1, IO2, DOUT, DIN = bits 0-3 on four neighbouring GPIOs
    assert [GPIO[g][1] for g in range(19, 23)] == ["A_IO1", "A_IO2", "A_DOUT", "A_DIN"]
    for n, p in nets.items():
        assert len(p) >= 2, f"net {n} has one pin: {p}"
        if n.startswith("S_"):
            assert not any(x.startswith("U") for x in p), n
    values = [v for r, (v, *_) in parts.items() if r[0] == "R"]
    for v in set(values):
        assert values.count(v) <= RESISTOR_SET.get(v, 0), f"{values.count(v)} x {v}: not in the resistor set"
    less, more = 1 - TOLERANCE, 1 + TOLERANCE
    low, high = R_DOWN * less / (R_DOWN * less + (R_IN + R_OUT) * more), R_DOWN * more / (R_DOWN * more + R_IN * less)
    assert HIGH_MIN * low >= 2.0, "the Pico reads high from 2.0 V"
    assert 5.72 * high <= 3.61 and 6.0 * high < 3.8, "Pico input: 3.6 V, absolute maximum 3.8 V"
    return low, high


# --- Drawing ----------------------------------------------------------------------------
out = []


def line(*p, c="#222"):
    out.append(f'<polyline points="{" ".join(f"{x},{y}" for x, y in p)}" fill="none" stroke="{c}" stroke-width="1.6"/>')


def text(x, y, s, size=13, anchor="start", c="#222", bold=False):
    w = ' font-weight="bold"' if bold else ""
    out.append(f'<text x="{x}" y="{y}" font-size="{size}" text-anchor="{anchor}" fill="{c}"{w}>{escape(s)}</text>')


def label(x, y, net, left=False):
    w = 8.1 * len(net) + 14
    c = "#a33" if net.startswith("S_") else "#168" if not net.startswith("B_") else "#555"
    if left:
        pts = [(x, y), (x - 8, y - 9), (x - w, y - 9), (x - w, y + 9), (x - 8, y + 9)]
        tx = x - 10 - (w - 14) / 2
    else:
        pts = [(x, y), (x + 8, y - 9), (x + w, y - 9), (x + w, y + 9), (x + 8, y + 9)]
        tx = x + 10 + (w - 14) / 2
    out.append(f'<polygon points="{" ".join(f"{a},{b}" for a, b in pts)}" fill="#fff" stroke="{c}" stroke-width="1.3"/>')
    text(tx, y + 4.5, net, 12, "middle", c)


def gnd(x, y):
    line((x, y), (x, y + 8))
    for i, w in enumerate((11, 7, 3)):
        line((x - w, y + 8 + 4 * i), (x + w, y + 8 + 4 * i))


def rail(x, y, n):
    line((x, y), (x, y - 10))
    line((x - 10, y - 10), (x + 10, y - 10))
    text(x, y - 15, n, 12, "middle", "#b50", True)


def res(x, y, ref, horizontal=True):
    """A resistor of 50 px starting at x, y."""
    v = parts[ref][0]
    if horizontal:
        out.append(f'<rect x="{x}" y="{y - 7}" width="50" height="14" fill="#fff" stroke="#222" stroke-width="1.6"/>')
        text(x + 25, y - 11, f"{ref} {v}", 11.5, "middle")
    else:
        out.append(f'<rect x="{x - 7}" y="{y}" width="14" height="40" fill="#fff" stroke="#222" stroke-width="1.6"/>')
        text(x + 12, y + 25, f"{ref} {v}", 11.5)


def cap(x, y, ref):
    line((x, y), (x, y + 16)), line((x - 12, y + 16), (x + 12, y + 16))
    line((x - 12, y + 22), (x + 12, y + 22)), line((x, y + 22), (x, y + 38))
    text(x + 17, y + 24, f"{ref} {parts[ref][0]}", 11.5)
    rail(x, y, parts[ref][1])
    gnd(x, y + 38)


def end(x, y, net, left=False):
    """What a pin's wire ends in."""
    if net is None:
        line((x - 5, y - 5), (x + 5, y + 5), c="#a33"), line((x - 5, y + 5), (x + 5, y - 5), c="#a33")
    elif net == "GND":
        gnd(x, y)
    elif net.startswith("+"):
        rail(x, y, net)
    else:
        label(x, y, net, left)


def chip(u, x, y):
    text(x, y - 14, f"{u}  SN74AHCT125N: {TITLE[u]}", 13.5, bold=True)
    out.append(f'<rect x="{x}" y="{y}" width="150" height="232" fill="#eef4ff" stroke="#222" stroke-width="2"/>')
    pins = chips[u]
    for i, p in enumerate([1, 2, 4, 5, 10, 9, 13, 12]):
        f, n = pins[p]
        yy = y + 18 + i * 28
        text(x + 8, yy + 5, str(p), 13, bold=True), text(x + 32, yy + 5, f, 12)
        step = 26 if i % 2 or not n or n.startswith("n") else 110 if p == 13 else 60  # keeps neighbouring supply symbols apart
        line((x, yy), (x - step, yy)), end(x - step, yy, n, True)
    for i, p in enumerate([14, 3, 6, 8, 11, 7]):
        f, n = pins[p]
        yy = y + 18 + [0, 1, 3, 5, 7, 6][i] * 28
        text(x + 142, yy + 5, str(p), 13, "end", bold=True), text(x + 118, yy + 5, f, 12, "end")
        line((x + 150, yy), (x + 176, yy)), end(x + 176, yy, n)


def draw():
    out.clear()
    W, H = 1420, 960
    text(30, 36, "Sharp 11-pin port to USB, breadboard prototype", 22, bold=True)
    text(30, 58, "Generated by schematic.py. Wires with the same label are connected.", 12.5, c="#555")
    text(40, 96, "J1  Sharp 11-pin port", 15, bold=True)
    out.append('<rect x="40" y="108" width="130" height="390" fill="#fffbe8" stroke="#222" stroke-width="2"/>')
    for p, (f, n) in PORT.items():
        y = 127 + (p - 1) * 35
        text(50, y + 5, str(p), 13, bold=True)
        text(162, y + 5, f, 12.5, "end", "#c00" if p == 2 else "#222", p == 2)
        line((170, y), (198, y)), end(198, y, n)
    text(40, 522, "Pin 2 is Sharp's POSITIVE rail (+6 V).", 13, c="#c00", bold=True)
    text(40, 540, "Never connect it. Ground is pin 3.", 13, c="#c00", bold=True)
    for title, x0, first in (("Inputs, 22k", 350, 1), ("Outputs to the Sharp, 2k2", 680, 7)):
        text(x0, 96, title, 15, bold=True)
        for i in range(6):
            r, y = f"R{first + i}", 134 + i * 50
            label(x0 + 80, y, parts[r][1], True), line((x0 + 80, y), (x0 + 95, y)), res(x0 + 95, y, r)
            line((x0 + 145, y), (x0 + 160, y)), label(x0 + 160, y, parts[r][2])
    text(350, 446, "Inputs to ground, 33k: the lower half of each divider. The Pico's own pull-downs are off.", 15, bold=True)
    for i in range(6):
        r, x = f"R{14 + i}", 365 + i * 118
        text(x, 472, parts[r][1], 12, "middle", "#168"), line((x, 478), (x, 490)), res(x, 490, r, False), gnd(x, 530)
    text(1030, 96, "U1  Raspberry Pi Pico H (RP2040)", 15, bold=True)
    rows = [(str(p), f"GP{g}", n) for g, (p, n) in GPIO.items()] + [("36", "3V3(OUT)", "+3V3"), ("40", "VBUS", "+5V"), ("18, 23, 28", "GND", "GND")]
    out.append(f'<rect x="1140" y="108" width="180" height="{len(rows) * 34 + 16}" fill="#eefaee" stroke="#222" stroke-width="2"/>')
    for i, (p, f, n) in enumerate(rows):
        y = 131 + i * 34
        text(1150, y + 5, p, 13, bold=True), text(1312, y + 5, f, 13, "end")
        line((1140, y), (1114, y)), end(1114, y, n, True)
    text(1330, 300, "USB to the", 12.5), text(1330, 316, "computer", 12.5)
    chip("U2", 210, 640), chip("U3", 650, 640)
    text(1000, 626, "Supply and reset state", 15, bold=True)
    cap(1020, 680, "C1")
    rail(1160, 680, "+3V3"), res(1160, 680, "R13", False), line((1160, 720), (1160, 734), (1180, 734))
    label(1180, 734, "nOE_DATA")
    text(1000, 790, "Both chips take 5 V from Pico pin 40.", 12.5)
    text(1000, 810, "Spare inputs are tied to the nearest supply.", 12.5)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" '
            f'font-family="Helvetica, Arial, sans-serif"><rect width="{W}" height="{H}" fill="#fff"/>' + "".join(out) + "</svg>\n")


# --- Breadboard -------------------------------------------------------------------------
# One 830-hole board. A hole is (column, row): row a to j, or a rail, "t+", "t-" above row j, "b+", "b-" below row a.
# A column's a-e are connected, and its f-j. Used are the upper - rail (ground) and the lower + rail (5 V).
# These are positions in the code only: column 1 is the leftmost hole, row j the top one. What is printed on the real
# board differs: A is the top row, J the bottom one, and the columns count from 1 at the right to 63 at the left.
# printed() translates; the drawing and Wiring.md show only printed names.
COLS = 63
ROW_Y = {"t+": 0, "t-": 1, "j": 4, "i": 5, "h": 6, "g": 7, "f": 8, "e": 11, "d": 12, "c": 13, "b": 14, "a": 15, "b+": 18, "b-": 19}
CHIP_COL = {"U2": 16, "U3": 35}  # column of pins 7 and 8: both chips have their notch to the right, as the Pico its USB
PITCH, LANE, LEFT = 22, 13, 95
HUE = {"BUSY": "#8e44ad", "XOUT": "#0b7fab", "IO1": "#c77700", "IO2": "#2e8b57", "DOUT": "#c2187a", "DIN": "#3f51b5",
       "ACK": "#8a5a2b", "XIN": "#5f7f00", "nOE": "#777777"}


def hue(net):
    if net in ("GND", "+5V", "+3V3"):
        return {"GND": "#111", "+5V": "#d40000", "+3V3": "#ff6a00"}[net]
    return next(c for k, c in HUE.items() if k in net.split("_"))


def printed(c, r):
    """Column and row as printed on the board."""
    return 64 - c, "ABCDEFGHIJ"["jihgfedcba".index(r)] if len(r) == 1 else {"t": "upper ", "b": "lower "}[r[0]] + r[1].replace("-", "\u2212")


def stands(h1, h2):
    """Holes too close together for a resistor to lie flat."""
    return math.hypot(h1[0] - h2[0], ROW_Y[h1[1]] - ROW_Y[h2[1]]) < 2.5


def chip_hole(u, p):
    return (CHIP_COL[u] + 7 - p, "f") if p <= 7 else (CHIP_COL[u] + p - 8, "e")


class Breadboard:
    def __init__(self):
        self.used = {}      # hole -> what sits in it
        self.legs = []      # (component pin, hole)
        self.wires = []     # (net, hole, hole, route)
        self.bodies = []    # (ref, hole, hole)
        self.place()

    def put(self, hole, what):
        c, r = hole
        assert r in ROW_Y and 1 <= c <= COLS, hole
        assert len(r) == 1 or self.rail_col(c), f"no rail hole at {hole}"
        assert hole not in self.used, f"{hole}: {what} and {self.used[hole]}"
        self.used[hole] = what
        return hole

    @staticmethod
    def rail_col(c):
        return 3 <= c <= 61 and (c - 3) % 6 < 5  # ten groups of five, in line with the columns

    def to_rail(self, net, hole, r):
        """A short wire to the nearest free hole of a rail."""
        near = min((c for c in range(1, COLS + 1) if self.rail_col(c) and (c, r) not in self.used), key=lambda c: (abs(c - hole[0]), c))
        self.wire(net, hole, (near, r))

    def leg(self, pin, hole):
        self.legs.append((pin, self.put(hole, pin)))

    def part(self, ref, h1, h2):
        self.leg(f"{ref}.1", h1), self.leg(f"{ref}.2", h2)
        self.bodies.append((ref, h1, h2))

    def wire(self, net, h1, h2, route=None):
        """route: None is straight, a list of points is a path, else x, channel, x ... with T and B the channels."""
        self.wires.append((net, self.put(h1, net), self.put(h2, net), route))

    def place(self):
        for p in range(3, 12):  # pins 1 and 2 have no place on the board. Pin 3 shares the column of U3's ground
            self.leg(f"J1.{p}", (38 - p, "g"))
        for u in CHIP_COL:
            for p in range(1, 15):
                self.leg(f"{u}.{p}", chip_hole(u, p))
        for p in range(1, 41):
            self.leg(f"U1.{p}", (64 - p, "h") if p <= 20 else (23 + p, "c"))
        # Resistors that reach from J1 to where the line goes
        self.part("R1", (34, "i"), (45, "i"))    # BUSY, above U3
        self.part("R2", (31, "f"), (31, "c"))    # XOUT, to the lower half
        self.part("R7", (19, "b"), (27, "f"))    # IO1
        self.part("R8", (28, "b"), (28, "f"))    # IO2, to the lower half
        self.part("R9", (35, "b"), (33, "f"))    # DOUT
        self.part("R10", (17, "i"), (30, "i"))   # DIN
        self.part("R11", (20, "h"), (29, "h"))   # ACK
        self.part("R12", (36, "h"), (32, "h"))   # XIN
        # Resistors that stand between neighbouring pins Y and A
        self.part("R3", (19, "d"), (20, "d"))
        self.part("R4", (16, "d"), (17, "d"))
        self.part("R5", (35, "d"), (36, "d"))
        self.part("R6", (17, "g"), (18, "g"))
        self.part("R13", (59, "a"), (57, "b"))
        self.part("C1", (41, "b"), (46, "a"))
        # The dividers' lower halves, to the two - rails. They have row a, so that no wire lies under them
        self.part("R14", (45, "j"), (42, "t-"))  # BUSY
        self.part("R15", (31, "a"), (31, "b-"))  # XOUT
        self.part("R16", (20, "a"), (21, "b-"))  # IO1
        self.part("R17", (17, "a"), (17, "b-"))  # IO2
        self.part("R18", (36, "a"), (36, "b-"))  # DOUT
        self.part("R19", (52, "a"), (52, "b-"))  # DIN
        # Signals
        self.wire("XOUT_IN", (31, "b"), (47, "a"), [31.45, "B", 47])
        self.wire("B_IO2", (28, "a"), (16, "a"), [28, "B", 16])
        self.wire("A_IO1", (48, "a"), (20, "b"), [48, "B", 19.55])
        self.wire("A_IO2", (49, "a"), (17, "b"), [49, "B", 16.55])
        self.wire("A_DOUT", (50, "a"), (36, "b"), [50, "B", 35.55])
        self.wire("A_DIN", (52, "b"), (18, "j"), [52.45, "B", 14.5, "T", 18])
        self.wire("ACK_OUT", (48, "j"), (21, "j"), [48, "T", 21])
        self.wire("XIN_OUT", (47, "j"), (37, "g"), [(46.5, 4.5), (42.5, 4.5), (42.5, 7)])
        self.wire("nOE_DATA", (57, "a"), (37, "a"), [57, "B", 37])
        self.wire("nOE_DATA", (37, "b"), (21, "a"), [36.55, "B", 21])
        self.wire("nOE_DATA", (21, "b"), (18, "a"), [20.55, "B", 18])
        self.wire("nOE_DATA", (18, "c"), (19, "g"))
        # Supply
        for c in (16, 22, 35, 38, 40, 41):
            self.to_rail("GND", (c, "j"), "t-")
        self.to_rail("GND", (46, "j"), "t-")
        self.to_rail("GND", (51, "a"), "b-")     # ground for the lower - rail
        for c in (22, 39, 40, 41, 63):
            self.to_rail("+5V", (c, "a"), "b+")

    # What is really connected, traced through the strips and wires, against the netlist
    @staticmethod
    def strip(hole):
        c, r = hole
        return r if len(r) == 2 else (c, "a-e" if r in "abcde" else "f-j")

    def check(self):
        up = {}

        def root(x):
            while up.setdefault(x, x) != x:
                x = up[x]
            return x
        first, *more = [self.strip(h) for pin, h in self.legs if pin in {f"U1.{p}" for p in PICO_GND}]
        for other in more:
            up[root(other)] = root(first)
        for _, a, b, _ in self.wires:
            assert root(self.strip(a)) != root(self.strip(b)), f"needless wire {a} {b}"
            up[root(self.strip(a))] = root(self.strip(b))
        found = defaultdict(set)
        for pin, hole in self.legs:
            found[root(self.strip(hole))].add(pin)
        for net, a, _, _ in self.wires:
            assert found[root(self.strip(a))] == set(nets[net]), f"{net}: {found[root(self.strip(a))] ^ set(nets[net])}"
        want = {frozenset(p) for p in nets.values()} | {frozenset([p]) for p in open_pins if p not in ("J1.1", "J1.2")}
        wired = {p for s in want for p in s}
        want |= {frozenset([f"U1.{p}"]) for p in range(1, 41) if f"U1.{p}" not in wired}
        got = {frozenset(p) for p in found.values() if p}
        assert got == want, f"breadboard differs from the netlist: {[sorted(x) for x in got ^ want]}"
        for c, r in self.used:
            assert not (c >= 44 and r in "defg"), f"{(c, r)} is under the Pico"
            assert not (c >= 44 and r in "bi") or (c, r) in ((57, "b"), (45, "i"), (52, "b")), f"{(c, r)} is tight beside the Pico"
        lying, own = [], {}
        for ref, (c1, r1), (c2, r2) in self.bodies:
            (x1, y1), (x2, y2) = (c1, ROW_Y[r1]), (c2, ROW_Y[r2])
            length = ((x1 - x2) ** 2 + (y1 - y2) ** 2) ** .5
            assert length <= 13, f"{ref} is too long"
            if ref[0] == "R" and length < 4:  # it stands
                assert stands((c1, r1), (c2, r2)), f"{ref} can neither lie nor stand"
                continue
            lying.append((ref, x1, y1, x2, y2))
            own[ref] = {self.strip((c1, r1)), self.strip((c2, r2))}
        # Bare leads: no lying part passes over a used hole of another strip or crosses another one
        for ref, x1, y1, x2, y2 in lying:
            for (c, r), what in self.used.items():
                if self.strip((c, r)) not in own[ref]:
                    t = max(0, min(1, ((c - x1) * (x2 - x1) + (ROW_Y[r] - y1) * (y2 - y1)) / ((x2 - x1) ** 2 + (y2 - y1) ** 2)))
                    d = ((x1 + t * (x2 - x1) - c) ** 2 + (y1 + t * (y2 - y1) - ROW_Y[r]) ** 2) ** .5
                    assert d >= .6, f"{ref} passes {d:.2f} from {what} in {(c, r)}"
        side = lambda a, b, c, d, x, y: (c - a) * (y - b) - (d - b) * (x - a)
        for i, (r, *p) in enumerate(lying):
            for q, *o in lying[i + 1:]:
                assert not (side(*p, *o[:2]) * side(*p, *o[2:]) < 0 and side(*o, *p[:2]) * side(*o, *p[2:]) < 0), f"{r} crosses {q}"

    def lanes(self):
        """Give every horizontal run in a channel a lane of its own."""
        runs = []
        for i, (*_, route) in enumerate(self.wires):
            if isinstance(route, list) and len(route) > 1 and isinstance(route[1], str):
                for k in range(1, len(route), 2):
                    runs.append((abs(route[k - 1] - route[k + 1]), i, k, route[k], *sorted((route[k - 1], route[k + 1]))))
        rows, lane = defaultdict(list), {}
        for _, i, k, ch, lo, hi in sorted(runs):
            n = next((n for n, r in enumerate(rows[ch]) if all(hi + .6 < a or b + .6 < lo for a, b in r)), len(rows[ch]))
            if n == len(rows[ch]):
                rows[ch].append([])
            rows[ch][n].append((lo, hi))
            lane[i, k] = n
        return lane, {ch: len(rows[ch]) for ch in "TB"}

    def draw(self):
        out.clear()
        lane, count = self.lanes()
        X = lambda c: round(LEFT + c * PITCH, 1)
        top = {"T": 88}
        top["S"] = top["T"] + count["T"] * LANE + 26
        top["B"] = top["S"] + 19 * PITCH + 30
        W, H = X(COLS) + 110, top["B"] + count["B"] * LANE + 139
        Y = lambda r: round(top["S"] + (ROW_Y[r] if isinstance(r, str) else r) * PITCH, 1)
        at = lambda h: (X(h[0]), Y(h[1]))
        lane_y = lambda ch, n: top[ch] + ((count[ch] - 1 - n) if ch == "T" else n) * LANE + 4
        box = lambda x, y, w, h, fill, stroke="#222", rx=3, sw=1.2: out.append(
            f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{rx}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}"/>')
        turned = lambda x, y, s, size, c="#222", a="middle", bold=False: out.append(
            f'<text transform="translate({x:.1f} {y:.1f}) rotate(-90)" font-size="{size}" text-anchor="{a}" fill="{c}"'
            f'{" font-weight=" + chr(34) + "bold" + chr(34) if bold else ""}>{escape(s)}</text>')
        text(30, 36, "Sharp 11-pin port to USB, on one breadboard", 22, bold=True)
        text(30, 58, "Generated by schematic.py and checked against its netlist. Every hole is listed in Wiring.md. Wires end at the "
                     "round dots; they connect to nothing they only cross.", 12.5, c="#555")
        box(X(.2), Y(-.8), X(COLS + .8) - X(.2), 20.6 * PITCH, "#faf8f2", "#b9b3a3", 6)
        box(X(.2), Y(9), X(COLS + .8) - X(.2), PITCH, "#e9e5d9", "none", 0)
        for r, c in (("t+", "#d40000"), ("t-", "#2255cc"), ("b+", "#d40000"), ("b-", "#2255cc")):
            y = Y(r) + (-.5 if r[1] == "+" else .5) * PITCH
            line((X(2), y), (X(62), y), c=c)
            for x in (1.2, 62.8):
                text(X(x), Y(r) + 5, r[1].replace("-", "\u2212"), 15, "middle", c, True)
        for c in range(1, COLS + 1):
            for r in ROW_Y:
                if len(r) == 1 or self.rail_col(c):
                    out.append(f'<circle cx="{X(c)}" cy="{Y(r)}" r="2.6" fill="#c9c4b6"/>')
            if (64 - c) % 5 == 0 or c == COLS:
                text(X(c), Y(2.9), str(64 - c), 12, "middle", "#555", True), text(X(c), Y(16.5), str(64 - c), 12, "middle", "#555", True)
        for r in "abcdefghij":
            for x in (.45, COLS + .55):
                text(X(x), Y(r) + 4, printed(1, r)[1], 12, "middle", "#555", True)
        # Pico, chips, port
        box(X(43.4), Y(5.45), 20.2 * PITCH, 8.1 * PITCH, "#2f7d4f", "#174a2c", 6)
        box(X(62.2), Y(8.85), 2 * PITCH, 1.4 * PITCH, "#c8ccd0", "#555", 3)
        text(X(64.4), Y(9.2), "USB", 12, bold=True), text(X(64.4), Y(9.9), "to computer", 10.5)
        text(X(53), Y(9.45), "U1  Raspberry Pi Pico H", 15, "middle", "#fff", True)
        text(X(53), Y(10.05), "from above, USB to the right, DEBUG socket to the left", 11, "middle", "#fff")
        names = {p: f"GP{g}" for g, (p, _) in {**GPIO, **RESERVED}.items()}
        names |= {p: "GND" for p in (3, 8, 13, 18, 23, 28, 33, 38)} | {36: "3V3", 40: "VBUS", 39: "VSYS", 37: "3V3EN", 35: "VREF", 30: "RUN"}
        for p in range(1, 41):
            x, low = X(64 - p if p <= 20 else 23 + p), p > 20
            turned(x + 4, Y(12.55 if low else 6.4), f"{p} {names[p]}", 9, "#fff", "start" if low else "end")
        for u, c in CHIP_COL.items():
            box(X(c - .45), Y(8.35), 6.9 * PITCH, 2.3 * PITCH, "#333", "#000", 3)
            out.append(f'<path d="M{X(c + 6.45)},{Y(9.15)} a8,8 0 0 0 0,15.4" fill="#faf8f2"/>')
            text(X(c + 3), Y(9.75), f"{u} 74AHCT125", 12, "middle", "#fff", True)
            for p in range(1, 15):
                text(X(chip_hole(u, p)[0]), Y(8.85 if p <= 7 else 10.45), str(p), 9, "middle", "#ddd")
        box(X(26.5), Y(6.55), 9 * PITCH, .9 * PITCH, "#444", "#000", 2)
        for p in range(3, 12):
            text(X(38 - p), Y(7) + 4, str(p), 10, "middle", "#fff", True)
        text(X(1.2), Y(4.2), "J1, pin and column:", 11.5, bold=True)
        for i, p in enumerate(range(11, 2, -1)):
            text(X(1.2), Y(5 + i * .8 + (i > 4) * 1.2), f"{p}  {PORT[p][0]}: {printed(38 - p, 'g')[0]}", 11.5)
        tags = []
        # Parts
        for ref, h1, h2 in self.bodies:
            (x1, y1), (x2, y2) = at(h1), at(h2)
            out.append(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="#888" stroke-width="2.4"/>')
            mx, my, v = (x1 + x2) / 2, (y1 + y2) / 2, parts[ref][0]
            if ref[0] == "C":
                out.append(f'<circle cx="{mx}" cy="{my}" r="9" fill="#f2a33a" stroke="#935a0c"/>')
                text(mx, my + 3.5, ref, 9, "middle", bold=True)
            elif stands(h1, h2):  # standing
                out.append(f'<circle cx="{x1}" cy="{y1}" r="8" fill="#e8d3a6" stroke="#8d7443"/>')
                text(mx, my + (19 if ref == "R13" else -10), f"{ref} {v}", 9, "middle", bold=True)
            else:
                a = math.degrees(math.atan2(y2 - y1, x2 - x1))
                a = a if -90 <= a < 90 else a - 180 if a >= 90 else a + 180
                out.append(f'<g transform="translate({mx:.1f} {my:.1f}) rotate({a})"><rect x="-27" y="-8" width="54" height="16" rx="5" '
                           f'fill="#e8d3a6" stroke="#8d7443"/>' + ("</g>" if h2[1] == "b-" else
                           f'<text y="3.6" font-size="10" text-anchor="middle" fill="#222">{ref} {v}</text></g>'))
                if h2[1] == "b-":  # a wire covers it: its name goes beside it
                    tags.append((mx - 32, my, f"{ref} {v}", "#222"))
        # Wires
        for i, (net, h1, h2, route) in enumerate(self.wires):
            (x1, y1), (x2, y2), c = at(h1), at(h2), hue(net)
            if route is None:
                d = f"M{x1},{y1} L{x2},{y2}"
            else:
                if isinstance(route[0], tuple):
                    pts = [(x1, y1)] + [(X(a), Y(b)) for a, b in route] + [(x2, y2)]
                else:
                    pts = [(x1, y1), (X(route[0]), y1)]
                    for k in range(1, len(route), 2):
                        y = lane_y(route[k], lane[i, k])
                        pts += [(X(route[k - 1]), y), (X(route[k + 1]), y)]
                        if abs(route[k - 1] - route[k + 1]) > 3:
                            tags.append(((X(route[k - 1]) + X(route[k + 1])) / 2, y, net, c))
                    pts += [(X(route[-1]), y2), (x2, y2)]
                d = "M" + " L".join(f"{a},{b}" for a, b in pts)
            out.append(f'<path d="{d}" fill="none" stroke="#fff" stroke-width="4.6" stroke-linejoin="round" opacity=".75"/>')
            out.append(f'<path d="{d}" fill="none" stroke="{c}" stroke-width="2.4" stroke-linejoin="round"/>')
            for x, y in ((x1, y1), (x2, y2)):
                out.append(f'<circle cx="{x}" cy="{y}" r="4" fill="{c}" stroke="#fff" stroke-width=".8"/>')
        for x, y, net, c in tags:
            for extra in (' stroke="#fff" stroke-width="5"', ""):  # a white edge first, then the name
                out.append(f'<text x="{x:.1f}" y="{y + 3.5:.1f}" font-size="10" text-anchor="middle" fill="{c}" font-weight="bold"{extra}>{net}</text>')
        y = H - 91
        for s in ("R3, R4, R5, R6 and R13 stand upright between their two holes. All others lie flat; keep their bare leads clear of each other.",
                  "Ground: both \u2212 rails. 5 V: the lower + rail. The upper + rail stays empty. R14 to R19 go to the \u2212 rails. C1 is 100n.",
                  "R1 goes in last. It passes above the wire XIN_OUT, which lies flat on the board.",
                  "Columns and rows are the printed ones: column 1 at the right, with the Pico's pin 1 in C1.",
                  "J1 runs from pin 11 on the left to pin 3 on the right. Pins 1 and 2 have no place here: pin 2, which Sharp calls GND, is +6 V."):
            text(30, y, s, 12.5, c="#c00" if s.startswith("J1") else "#333", bold=s.startswith("J1"))
            y += 19
        return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W:.0f} {H:.0f}" width="{W:.0f}" height="{H:.0f}" '
                f'font-family="Helvetica, Arial, sans-serif"><rect width="{W:.0f}" height="{H:.0f}" fill="#fff"/>' + "".join(out) + "</svg>\n")

    def table(self):
        
        def name(h):
            c, r = printed(*h)
            return f"{r}{c}" if len(r) == 1 else f"{r} rail, at {c}"
        legs = dict(self.legs)
        md = ["", "## On the breadboard", "", "The drawing is [breadboard.svg](breadboard.svg). One board with 63 columns is enough.", "",
              "The names are the ones printed on the board, with the Pico and its USB socket at the right: rows A to J from top to bottom, columns 1 to 63 "
              "from right to left. `C12` is row C, column 12. The rail holes are in line with the columns.", "",
              "**Ground is both \u2212 rails, 5 V the lower + rail.** The upper + rail stays empty.", "",
              f"To plug in: 3 modules, the cable, {len(self.bodies)} resistors and capacitors, {len(self.wires)} wires, {sum(len(b[1]) == 2 for _, _, b, _ in self.wires)} of them short ones to a rail. "
              "Plug in the short wires first, flat on the board, then the resistors R14 to R19, then the long wires, then the other resistors. R1 comes last: it passes above the wire `XIN_OUT`.", "", "| Part | Where |", "|---|---|"]
        for u in CHIP_COL:
            md.append(f"| {u} | pin 1 in {name(legs[u + '.1'])}, pin 14 in {name(legs[u + '.14'])}, notch to the right |")
        md += [f"| U1, Pico H | pin 1 in {name(legs['U1.1'])}, pin 40 in {name(legs['U1.40'])}, USB to the right |",
               f"| J1 | pin 11 in {name(legs['J1.11'])} to pin 3 in {name(legs['J1.3'])}; pins 1 and 2 are not on the board |", "",
               "| Part | Value | Leg 1 | Leg 2 | Mounted |", "|---|---|---|---|---|"]
        for r, v in parts.items():
            (c1, r1), (c2, r2) = legs[r + ".1"], legs[r + ".2"]
            md.append(f"| {r} | {v[0]} | {name((c1, r1))} | {name((c2, r2))} | {'standing' if stands((c1, r1), (c2, r2)) else 'flat'} |")
        md += ["", f"The {len(self.wires)} wires:", "", "| Net | From | To |", "|---|---|---|"]
        md += [f"| `{n}` | {name(a)} | {name(b)} |" for n, a, b, _ in sorted(self.wires, key=lambda w: (w[0] not in ("GND", "+5V", "+3V3"), w[0]))]
        return md


def wiring(low, high, board):
    md = ["# Wiring, breadboard prototype", "", "Generated by `schematic.py`; don't edit. The drawing is [schematic.svg](schematic.svg).", "",
          "**J1 pin 2, which Sharp calls GND, is the positive rail (+6 V). Leave it open. Ground is pin 3.**", "",
          "## Chips, pin by pin", "", "| Pin | Function | " + " | ".join(chips) + " |", "|---|---|" + "---|" * len(chips)]
    for p in range(1, 15):
        md.append(f"| {p} | {chips['U2'][p][0]} | " + " | ".join(f"`{c[p][1]}`" if c[p][1] else "open" for c in chips.values()) + " |")
    md += ["", "U2 and U3 are SN74AHCT125N. All supplies come from the Pico: 5 V from pin 40, 3.3 V from pin 36, ground from pins 18, 23 and 28.", "",
           "## Resistors and capacitors", "", "| Part | Value | From | To | Use |", "|---|---|---|---|---|"]
    md += [f"| {r} | {v} | `{a}` | `{b}` | {u} |" for r, (v, a, b, u) in parts.items()]
    md += ["", "## Sharp's port", "", "| J1 | Sharp's name | Net |", "|---|---|---|"]
    md += [f"| {p} | {f} | {f'`{n}`' if n else 'open'} |" for p, (f, n) in PORT.items()]
    md += ["", "## Pico pins", "", "| GPIO | Pin | Net |", "|---|---|---|"]
    md += [f"| GP{g} | {p} | `{n}` |" for g, (p, n) in GPIO.items()]
    md += ["", "Not used now:", "", "| GPIO | Pin | Meant for |", "|---|---|---|"]
    md += [f"| GP{g} | {p} | {u} |" for g, (p, u) in RESERVED.items()]
    md += ["", "The debug probe plugs into the DEBUG socket on the Pico H itself (SWCLK, GND, SWDIO). "
           "Its serial side goes to GP0 and GP1, crossed: the probe's RX to pin 1, its TX to pin 2, its ground to any ground pin of the Pico."]
    md += board.table()
    md += ["", "## Levels to expect", "", "| Point | Level |", "|---|---|",
           f"| Pico input, Sharp's line high at {HIGH_MIN} V, the lowest measured | {HIGH_MIN * low:.2f} to {HIGH_MIN * high:.2f} V; the Pico reads high from 2.0 V |",
           f"| the same at 5.5 V | {5.5 * low:.2f} to {5.5 * high:.2f} V |",
           f"| the same at 5.72 V, the highest measured so far | {5.72 * low:.2f} to {5.72 * high:.2f} V; 3.6 V is the limit for normal use |",
           f"| the same at 6.0 V | {6 * low:.2f} to {6 * high:.2f} V; 3.8 V is the absolute maximum, so don't connect a Sharp with more than 6.0 V |",
           "| `S_…`, driven high by U2 or U3 | a little under 5 V |", "",
           "The ranges come from the resistors' tolerance, 5 %."]
    return "\n".join(md) + "\n"


if __name__ == "__main__":
    low, high = check()
    (HERE / "schematic.svg").write_text(draw())
    board = Breadboard()
    board.check()
    (HERE / "breadboard.svg").write_text(board.draw())
    (HERE / "Wiring.md").write_text(wiring(low, high, board))
    print(f"{len(nets)} nets, {len(parts)} resistors and capacitors, {len(board.wires)} wires, open pins {open_pins}, all checks passed")
