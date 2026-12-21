"""The circuit of schematic.py on a 7 x 9 cm dot board: placement and wires. dotboard.py checks them against the netlist
and writes perfboard-top.svg, perfboard-solder.svg and Perfboard.md. The long, narrow version is perfboard_long.py.

Same parts and Pico pins as the breadboard, so the same firmware. Two differences: the chips' gates are used in another
order, which saves crossings, and each chip has its own 100n.

Run:  uv run --no-project hardware/perfboard.py      (no dependencies)
Change the design here, never in the three generated files.
"""
from dotboard import Board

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

WORDS = {
    "title": "# Build on a dot board",
    "why": "**Take a board with single dots, 7 x 9 cm, 26 x 31 holes, 2.54 mm pitch, plated through if possible.** A board with copper rows doesn't fit this shape: "
           "the Pico's pins run from left to right and the port's 11 pins from top to bottom, so rows in either direction short one of the two. "
           "On a solder-in breadboard, a column of header pins even joins five lines of the Sharp.",
    "board": "| dot board, 7 x 9 cm | 26 rows, 31 columns |",
    "holes": "Seen from the parts' side, with the Pico at the left: rows A to Z from top to bottom, columns 1 to 31 from left to right. `F13` is row F, column 13. "
             "What is printed on your board may differ, so mark A1 and the columns 10, 20 and 30 on both sides.",
    "trim": "**Trim the right edge** to at most 1.5 mm beyond column 31. 31 holes take 76 mm of the 90 mm, so about 7 mm of bare edge is left on each side, and the header's pins would hardly reach past it.",
    "debug": "The space beside it is free of tall parts.",
    "probe": ("top", "middle", "bottom"),
    "spare": "U2's pins 11 to 13 and U3's pins 1 to 3",
}

if __name__ == "__main__":
    Board(script="perfboard.py", doc="Perfboard.md", drawings="perfboard", cols=COLS, rows=ROWS, pico_pin1=PICO_PIN1, pico_pin40=PICO_PIN40,
          j1_pin1=J1_PIN1, chip_pin1=CHIP_PIN1, use=USE, probe=PROBE, place=PLACE, bare=BARE, insulated=INSULATED,
          caps={"C1": "U2", "C2": "U3"}, words=WORDS).write()
