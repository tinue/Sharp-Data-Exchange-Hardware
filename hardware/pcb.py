"""The circuit of schematic.py as a printed circuit board, with a microSD slot: placement, tracks and ground planes.
Writes pcb/sharp-interface.kicad_pcb.

Run with KiCad's own Python, which has the module pcbnew:
  /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3 hardware/pcb.py
Then the rule check:
  kicad-cli pcb drc --severity-all -o /tmp/drc.txt hardware/pcb/sharp-interface.kicad_pcb
Change the design here, never in the generated board.
"""
import os
from pathlib import Path

import pcbnew

import schematic
from pcb_router import Router, VIA, VIA_HOLE

LIB = Path(os.environ.get("KICAD_FOOTPRINTS", "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints"))
OUT = Path(__file__).parent / "pcb" / "sharp-interface.kicad_pcb"
ORIGIN = 100, 80  # of the board on KiCad's sheet, mm

# --- The design -------------------------------------------------------------------------
# mm from the board's top left corner. Seen from the parts' side: USB to the left, the Sharp to the right, the card in front.
WIDTH, HEIGHT = 59.5, 42.5
R, C = ("Resistor_SMD", "R_0603_1608Metric"), ("Capacitor_SMD", "C_0603_1608Metric")
SO14 = ("Package_SO", "SOIC-14_3.9x8.7mm_P1.27mm")
# J1 is soldered in from below: its pins are 3 mm above the table when the Sharp lies flat (measured on a PC-1403), and
# 1.27 mm from the board. So the board's underside is 4.27 mm above the table: room for solder joints, screws and feet.
JX, JY = 58, 8.5  # J1's pin 1. The board ends 1.5 mm behind the pins' row, so that they reach into the Sharp
FOOTPRINT = {
    "U1": ("Module", "RaspberryPi_Pico_Common_THT"), "U2": SO14, "U3": SO14,
    "J1": ("Connector_PinHeader_2.54mm", "PinHeader_1x11_P2.54mm_Horizontal"),
    "J2": ("Connector_PinHeader_2.54mm", "PinHeader_1x03_P2.54mm_Vertical"),
    "J3": ("Connector_PinHeader_2.54mm", "PinHeader_1x08_P2.54mm_Vertical"),
    "J4": ("Connector_Card", "microSD_HC_Hirose_DM3AT-SF-PEJM5"),
}
PLACE = {  # x, y, degrees counterclockwise
    "U1": (2.2, 20.3, 90), "U2": (45.2, 11.4, 0), "U3": (31.6, 11.4, 0), "J1": (JX, JY, 0),
    "J2": (3.6, 25.2, 0), "J3": (46.98, 28.8, 270), "J4": (17, 33.5, 0),
    # one resistor beside each of J1's lines
    "R1": (53.6, JY + 3 * 2.54, 180), "R9": (53.6, JY + 4 * 2.54, 0), "R12": (53.6, JY + 5 * 2.54, 0), "R2": (53.6, JY + 6 * 2.54, 180),
    "R10": (53.6, JY + 7 * 2.54, 0), "R11": (53.6, JY + 8 * 2.54, 0), "R8": (53.6, JY + 9 * 2.54, 0), "R7": (53.6, JY + 10 * 2.54, 0),
    # between the chips
    "R3": (38.4, 9, 90), "R4": (38.4, 13.4, 90), "R6": (40.2, 13.4, 90), "R5": (36.6, 13.4, 90),
    "R16": (40.2, 5.2, 0), "R17": (36.6, 5.2, 0), "R18": (25.6, 9, 90), "R19": (25.6, 13.4, 90),
    "R14": (46, 24.4, 0), "R15": (41.5, 24.4, 0), "R13": (21.5, 8, 0), "C1": (45.2, 4.9, 0), "C2": (31.6, 4.9, 0),
    # at the card
    "R20": (21.5, 23, 90), "R21": (19.7, 23, 90), "R22": (12.2, 23, 90), "R23": (10.4, 23, 90), "R24": (23.3, 23, 90),
    "C3": (15.2, 23, 90), "C4": (17.4, 23, 90),
}
HOLES = [(4, 38.4), (55, 38.4), (55.8, 3.2)]  # M2.5
# For M2 standoffs under the module on J3. Its own 2 mm holes are 20.3 mm apart. They are about
# 8 mm from its pins (tried on a 1:1 print; the photo says 7.7 mm); the holes are oval to allow for that. Sideways, its pins are about
# .25 mm off the middle (photo).
MODULE_HOLES = [(46.98 - 3.5 * 2.54 - .25 + d, 28.8 + 8) for d in (-10.15, 10.15)]
MODULE_HOLE = 2.5, 3.0
CARD = {1: "SD_DAT2", 2: "SD_CS", 3: "SD_MOSI", 4: "+3V3", 5: "SD_SCK", 6: "GND", 7: "SD_MISO", 8: "SD_DAT1", 9: "SD_CD", 10: "GND", "SH": "GND"}
# J3 is turned: the module points away from the Pico, over the front edge, or it would hit the Pico's sockets
MODULE = ["+5V", None, "GND", "SD_SCK", "SD_MISO", "SD_MOSI", "SD_CS", "SD_CD"]  # Adafruit's MicroSD breakout board+
MODULE_TEXT = ["5V", "3V", "GND", "CLK", "DO", "DI", "CS", "CD"]
PROBE = {1: ("UART_TX", "GP0"), 2: ("GND", "GND"), 3: ("UART_RX", "GP1")}
PICO_MORE = {0: "UART_TX", 1: "UART_RX", 2: "SD_SCK", 3: "SD_MOSI", 4: "SD_MISO", 5: "SD_CS", 8: "SD_CD"}
MORE_PARTS = {  # value, net, net
    "C2": ("100n", "+5V", "GND"), "C3": ("10u", "+3V3", "GND"), "C4": ("100n", "+3V3", "GND"),
    "R20": ("10k", "+3V3", "SD_CS"), "R21": ("10k", "+3V3", "SD_MOSI"), "R22": ("10k", "+3V3", "SD_MISO"),
    "R23": ("10k", "+3V3", "SD_DAT1"), "R24": ("10k", "+3V3", "SD_DAT2"),
}
NOT_FITTED = {"J1", "J2", "J3", "U1"}  # by the board maker: the headers are soldered by hand
ORDER = {  # value: manufacturer, part number, description
    "2k2": ("Yageo", "RC0603FR-072K2L", "Resistor 2.2k 1% 0603"), "10k": ("Yageo", "RC0603FR-0710KL", "Resistor 10k 1% 0603"),
    "22k": ("Yageo", "RC0603FR-0722KL", "Resistor 22k 1% 0603"), "33k": ("Yageo", "RC0603FR-0733KL", "Resistor 33k 1% 0603"),
    "100n": ("Samsung Electro-Mechanics", "CL10B104KB8NNND", "Capacitor 100nF 50V X7R 0603"),
    "10u": ("Samsung Electro-Mechanics", "CL10A106KP8NNNC", "Capacitor 10uF 10V X5R 0603"),
    "SN74AHCT125D": ("Texas Instruments", "SN74AHCT125DR", "Quad bus buffer, 3-state, SOIC-14"),
    "DM3AT-SF-PEJM5": ("Hirose", "DM3AT-SF-PEJM5", "microSD card slot, push-push, SMD"),
}
WIDTHS = {"+5V": .5, "+3V3": .5}
SIGNAL = .25

mm = pcbnew.FromMM


def at(x, y):
    return pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))


def netlist():
    """(part, pin) -> net, and part -> value. The wiring to the Sharp is schematic.py's, unchanged."""
    schematic.check()
    pins = {("J1", str(p)): n for p, (_, n) in schematic.PORT.items()}
    pins.update({("U1", str(p)): n for p, n in schematic.GPIO.values()})
    pins.update({("U1", str(p)): n for p, (_, n) in schematic.PICO_POWER.items()})
    for g, n in PICO_MORE.items():
        pins["U1", str(schematic.RESERVED[g][0])] = n
    values = {"U1": "Raspberry Pi Pico H", "U2": "SN74AHCT125D", "U3": "SN74AHCT125D", "J1": "to the Sharp", "J2": "UART",
              "J3": "SD module (or J4)", "J4": "DM3AT-SF-PEJM5"}
    for u, chip in schematic.chips.items():
        pins.update({(u, str(p)): n for p, (_, n) in chip.items()})
    for r, (v, a, b, *_) in {**schematic.parts, **MORE_PARTS}.items():
        values[r] = v
        pins[r, "1"], pins[r, "2"] = a, b
    pins.update({("J4", str(p)): n for p, n in CARD.items()})
    pins.update({("J3", str(i)): n for i, n in enumerate(MODULE, 1)})
    pins.update({("J2", str(p)): n for p, (n, _) in PROBE.items()})
    return pins, values


def text(board, s, x, y, size=.9, angle=0, layer=pcbnew.F_SilkS):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(s), t.SetPosition(at(x, y)), t.SetLayer(layer), t.SetTextAngleDegrees(angle)
    t.SetMirrored(layer == pcbnew.B_SilkS)
    t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))), t.SetTextThickness(mm(.15))
    board.Add(t)


def below(f):
    """A single row of pins put in from the back. The holes and their numbers stay; the drawing and the 3D model change sides."""
    back = {pcbnew.F_SilkS: pcbnew.B_SilkS, pcbnew.F_CrtYd: pcbnew.B_CrtYd, pcbnew.F_Fab: pcbnew.B_Fab}
    for g in [*f.GraphicalItems(), f.Reference(), f.Value()]:
        if g.GetLayer() in back:
            g.SetLayer(back[g.GetLayer()])
            if hasattr(g, "SetMirrored"):
                g.SetMirrored(True)
    row = max(p.GetPosition().y for p in f.Pads()) - min(p.GetPosition().y for p in f.Pads())
    models = f.Models()
    for i in range(len(models)):
        m = models[i]
        m.m_Rotation.x += 180
        m.m_Offset.y -= pcbnew.ToMM(row)
        m.m_Offset.z -= 1.6
        models[i] = m  # it was a copy


def build():
    pins, values = netlist()
    assert set(values) == set(PLACE), set(values) ^ set(PLACE)
    OUT.parent.mkdir(exist_ok=True)
    board = pcbnew.NewBoard(str(OUT))
    nets = {}
    for n in sorted({n for n in pins.values() if n}):
        nets[n] = pcbnew.NETINFO_ITEM(board, n)
        board.Add(nets[n])
    board.GetDesignSettings().SetAuxOrigin(at(0, HEIGHT))  # Gerbers and placement file count from the front left corner
    outline = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_RECT)
    outline.SetStart(at(0, 0)), outline.SetEnd(at(WIDTH, HEIGHT)), outline.SetLayer(pcbnew.Edge_Cuts), outline.SetWidth(mm(.1))
    board.Add(outline)

    router, seen = Router(WIDTH, HEIGHT), set()
    here = lambda p: (pcbnew.ToMM(p.x) - ORIGIN[0], pcbnew.ToMM(p.y) - ORIGIN[1])
    for ref, value in values.items():
        lib, name = FOOTPRINT.get(ref) or (R if ref[0] == "R" else C)
        f = pcbnew.FootprintLoad(str(LIB / f"{lib}.pretty"), name)
        x, y, angle = PLACE[ref]
        f.SetFPID(pcbnew.LIB_ID(lib, name)), f.SetReference(ref), f.SetValue(value)
        f.SetPosition(at(x, y)), f.SetOrientationDegrees(angle)
        if ref == "J1":  # no hole for pin 2, the Sharp's +6 V: it has to be pulled out of the header
            f.RemoveNative(f.FindPadByNumber("2"))
        if ref == "U1":  # areas for the Pico W's antenna and for the USB plug; neither applies
            for z in list(f.Zones()):
                f.RemoveNative(z)
            for g in [g for g in f.GraphicalItems() if g.GetLayer() == pcbnew.F_CrtYd]:  # it stands in sockets, 8.5 mm up: parts fit below
                f.RemoveNative(g)
        if ref == "J1":  # its pins and body reach over the board's edge
            for g in [g for g in f.GraphicalItems() if g.GetLayer() == pcbnew.F_SilkS and g.GetBoundingBox().GetRight() > at(WIDTH - .2, 0).x]:
                f.RemoveNative(g)
            below(f)
        if ref in NOT_FITTED:
            f.SetDNP(True)
            for pad in f.Pads():  # no solder paste on pads that stay empty
                pad.SetLayerSet(pad.GetLayerSet().RemoveLayer(pcbnew.F_Paste))
        else:
            for name, v in zip(("Manufacturer", "MPN", "Description"), ORDER[value]):
                f.SetField(name, v)
                f.GetField(name).SetVisible(False)
        board.Add(f)
        if ref[0] in "RC":  # no room for their names; they are on the layer F.Fab
            f.Reference().SetVisible(False)
        f.Reference().SetTextSize(pcbnew.VECTOR2I(mm(.8), mm(.8))), f.Reference().SetTextThickness(mm(.13))
        for pad in f.Pads():
            n = pins.get((ref, pad.GetNumber()))
            seen.add((ref, pad.GetNumber()))
            if n:
                pad.SetNet(nets[n])
            through = pad.GetAttribute() != pcbnew.PAD_ATTRIB_SMD
            box = pad.GetBoundingBox()
            router.pad(n, (0, 1) if through else (0,), *here(pad.GetPosition()), pcbnew.ToMM(box.GetWidth()), pcbnew.ToMM(box.GetHeight()), through)
        for z in f.Zones():
            if z.GetDoNotAllowTracks():
                b = z.GetBoundingBox()
                router.keepouts.append(((0,), *here(b.GetOrigin()), *here(b.GetEnd())))
    missing = {k for k, n in pins.items() if n} - seen
    assert not missing, f"no such pad: {missing}"

    for i, (x, y) in enumerate(HOLES + MODULE_HOLES, 1):
        name = "MountingHole_2.7mm_M2.5" if (x, y) in HOLES else "MountingHole_2.5mm"
        f = pcbnew.FootprintLoad(str(LIB / "MountingHole.pretty"), name)
        f.SetFPID(pcbnew.LIB_ID("MountingHole", name)), f.SetReference(f"H{i}"), f.SetPosition(at(x, y))
        f.Reference().SetVisible(False)
        if (x, y) in MODULE_HOLES:
            for pad in f.Pads():
                oval = pcbnew.VECTOR2I(*map(mm, MODULE_HOLE))
                pad.SetShape(pcbnew.PAD_SHAPE_OVAL), pad.SetSize(oval), pad.SetDrillShape(pcbnew.PAD_DRILL_SHAPE_OBLONG), pad.SetDrillSize(oval)
        board.Add(f)
        router.keepouts.append(((0, 1), x - 2.3, y - 2.3, x + 2.3, y + 2.3))

    ground = [("GND", i, .3) for i, p in enumerate(router.pads) if p[0] == "GND" and not p[-1]]
    size = lambda n: max(p[4] for p in router.pads if p[0] == n) - min(p[2] for p in router.pads if p[0] == n)
    jobs = ground + [(n, None, WIDTHS.get(n, SIGNAL)) for n in sorted(set(nets) - {"GND"}, key=lambda n: (size(n), n))]
    tries = router.run(jobs)

    vias = 0
    for (net, *_), items in router.tracks.items():
        for kind, *v in items:
            if kind == "via":
                t = pcbnew.PCB_VIA(board)
                t.SetPosition(at(*v)), t.SetWidth(mm(VIA)), t.SetDrill(mm(VIA_HOLE))
                vias += 1
            else:
                layer, x0, y0, x1, y1, w = v
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(at(x0, y0)), t.SetEnd(at(x1, y1)), t.SetWidth(mm(w)), t.SetLayer((pcbnew.F_Cu, pcbnew.B_Cu)[layer])
            t.SetNet(nets[net])
            board.Add(t)

    for x, y in router.stitch("GND", 4):
        t = pcbnew.PCB_VIA(board)
        t.SetPosition(at(x, y)), t.SetWidth(mm(VIA)), t.SetDrill(mm(VIA_HOLE)), t.SetNet(nets["GND"])
        board.Add(t)
        vias += 1

    text(board, "Sharp Pocket Interface", 38, 33.2, 1.1)
    text(board, "J1: from below, without pin 2", 42.5, 40, .9)
    text(board, "J1 on this side, without pin 2", 42.5, 40, .9, layer=pcbnew.B_SilkS)
    for i, s in enumerate(MODULE_TEXT):
        text(board, s, 46.98 - i * 2.54, 31.2, .8)
    for i, (_, s) in PROBE.items():
        text(board, s, 6.6, 25.2 + (i - 1) * 2.54, .8)

    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer), z.SetNet(nets["GND"]), z.SetLocalClearance(mm(.25)), z.SetMinThickness(mm(.25))
        z.SetThermalReliefGap(mm(.3)), z.SetThermalReliefSpokeWidth(mm(.4))
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        shape = z.Outline()
        shape.NewOutline()
        for x, y in ((.4, .4), (WIDTH - .4, .4), (WIDTH - .4, HEIGHT - .4), (.4, HEIGHT - .4)):
            shape.Append(at(x, y))
        board.Add(z)
    pcbnew.SaveBoard(str(OUT), board)
    board = pcbnew.LoadBoard(str(OUT))  # filling the new board crashes KiCad 10.0.9, filling a loaded one doesn't
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(str(OUT), board)
    print(f"{len(values)} parts, {len(nets)} nets, {vias} vias, {tries} routing runs: {OUT}")


if __name__ == "__main__":
    build()
