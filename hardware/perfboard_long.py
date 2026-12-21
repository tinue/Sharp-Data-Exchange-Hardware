"""The circuit of schematic.py on a long, narrow dot board, shaped like the breadboard: placement and wires. dotboard.py
checks them against the netlist and writes perfboard-long-top.svg, perfboard-long-solder.svg and Perfboard-Long.md.
The 7 x 9 cm version, the baseline, is perfboard.py.

Run:  uv run --no-project hardware/perfboard_long.py      (no dependencies)
Change the design here, never in the three generated files.
"""
from dotboard import Board

# --- The design -------------------------------------------------------------------------
# A hole is row and column, seen from the parts' side: A1 is top left, N46 bottom right.
COLS, ROWS = 46, 14
PICO_PIN1, PICO_PIN40 = "J1", "C1"       # USB to the left
J1_PIN1 = "B46"                          # pins downwards; pin 2 is pulled out
CHIP_PIN1 = {"U2": "L32", "U3": "J24"}   # notch to the left
USE = {"U2": ["XIN", "ACK", "IO1", "DIN"], "U3": [None, None, "IO2", "DOUT"]}  # what each gate drives; None: spare
PROBE = {"L2": ("RX", "UART_RX"), "L3": ("GND", "GND"), "L4": ("TX", "UART_TX")}  # named after the Pico's pins
PLACE = {
    "R1": "D22 H22", "R2": "H44 D44", "R3": "L39 H39", "R4": "F33 F29", "R5": "E27 E23", "R6": "G35 G31", "R7": "L40 L44",
    "R8": "K41 K45", "R9": "E29 E33", "R10": "I40 I44", "R11": "N39 N43", "R12": "M34 M38", "R13": "B3 B7", "R14": "K22 K26",
    "R15": "C41 C45", "R16": "A37 A41", "R17": "F28 B28", "R18": "B14 B18", "R19": "B12 B8", "C1": "I31 K31", "C2": "H23 J23",
}
# Bare wires on the solder side: from hole to hole, straight between the holes named. None may touch another net.
BARE = [
    ("GND", "C18 B18 B45 D45 D46"), ("GND", "A41 B41"), ("GND", "B8 C8"), ("GND", "L3 J3"), ("GND", "J18 L18 L23 J23"),
    ("GND", "K23 K38 L38"), ("GND", "J25 K25"), ("GND", "J30 K30"), ("GND", "L32 K32"), ("GND", "L35 K35"),
    ("+5V", "C1 G1 G24 J24"), ("+5V", "H23 G23"), ("+5V", "I24 I32"), ("+5V", "J27 I27"), ("+5V", "J28 I28"), ("+3V3", "B3 B5 C5"),
    ("nOE_DATA", "C7 F7 F25 H25 H33 J33 J36 I36"), ("nOE_DATA", "B7 C7"), ("nOE_DATA", "G28 H28"),
    ("S_BUSY", "D22 D43 E43 E46"), ("S_DOUT", "E33 E42 F42 F46"), ("S_XIN", "M38 M42 G42 G46"), ("S_XOUT", "H44 H46"),
    ("S_DIN", "I44 I46"), ("S_ACK", "N43 J43 J46"), ("S_IO2", "K45 K46"), ("S_IO1", "L44 L46"),
    ("B_IO1", "I38 I39 L39"), ("B_IO1", "L39 L40"), ("B_IO2", "G30 F30 F41 K41"), ("B_DOUT", "E27 G27"), ("B_DOUT", "E29 E27"),
    ("B_DIN", "I35 G35 G40 I40"), ("B_ACK", "N39 N37 L37"), ("B_XIN", "M34 L34"),
    ("A_IO1", "C16 A16 A37"), ("A_IO1", "H39 H37 I37"), ("A_IO2", "F28 F29"), ("A_IO2", "F29 G29"),
    ("A_DOUT", "C14 E14 E26 G26"), ("A_DOUT", "B14 C14"), ("A_DIN", "B12 C12"), ("A_DIN", "G31 G34 I34"),
    ("BUSY_IN", "J19 K19 K22 H22"), ("XOUT_IN", "C17 D17 D21 C21 C44 D44"), ("ACK_OUT", "J16 N16 N36 L36"), ("XIN_OUT", "J17 M17 M33 L33"),
    ("UART_TX", "L4 M4 M1 J1"), ("UART_RX", "L2 J2"),
]
INSULATED = [("A_IO1", "A37", "H39"), ("A_IO2", "C15", "F28"), ("A_DIN", "B12", "I34")]

WORDS = {
    "title": "# Build on a long, narrow dot board",
    "why": "The parts stand in one line, as on the breadboard: Pico, U3, U2, the Sharp's connector. The board is about 36 x 117 mm. "
           "The [7 x 9 cm board](Perfboard.md) is the alternative with the same circuit. Neither is built yet.\n\n"
           "The board sticks out about 12 cm from the Sharp and is held only by the connector's pins. Lay both on a table, and don't pull at the USB cable.\n\n"
           "**Take a board with single dots, 2.54 mm pitch, plated through if possible, and saw it to 14 rows x 46 columns.** "
           "A 9 x 15 cm board with 33 x 54 holes gives two. A board with copper rows, or a solder-in breadboard, doesn't work: "
           "its rows would join the lines of the Sharp's connector, whose 11 pins stand across the board.",
    "board": "| dot board, sawn to size | 14 rows, 46 columns, for example from 9 x 15 cm |",
    "holes": "Seen from the parts' side, with the Pico at the left: rows A to N from top to bottom, columns 1 to 46 from left to right. `F13` is row F, column 13. "
             "What is printed on your board may differ, so mark A1 and the columns 10, 20, 30 and 40 on both sides.",
    "trim": "**Saw the board** through the holes of the row below N and of the column right of 46, then file the edges until at most 1.5 mm is left beyond column 46, "
            "or the header's pins don't reach into the Sharp. Leave the copper dots of rows A and N whole: wires run along both.",
    "debug": "Only 3 columns are free beside it, then comes U3, so the cable runs over the chips, as on the breadboard. Check that the plug goes in before you solder U3's socket.",
    "probe": ("left", "middle", "right"),
    "spare": "U3's pins 1 to 6",
}

if __name__ == "__main__":
    Board(script="perfboard_long.py", doc="Perfboard-Long.md", drawings="perfboard-long", cols=COLS, rows=ROWS, pico_pin1=PICO_PIN1, pico_pin40=PICO_PIN40,
          j1_pin1=J1_PIN1, chip_pin1=CHIP_PIN1, use=USE, probe=PROBE, place=PLACE, bare=BARE, insulated=INSULATED,
          caps={"C1": "U2", "C2": "U3"}, words=WORDS).write()
