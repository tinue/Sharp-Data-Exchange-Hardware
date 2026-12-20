"""Restarts the plugged-in interface as the Pico's USB drive, ready for picotool load."""
import sys
from pathlib import Path

import serial
from serial.tools import list_ports

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "protocol"))
from frames import frame

port = next((p.device for p in list_ports.comports() if (p.vid, p.pid) == (0x1209, 0x0001)), None)
if not port:
    sys.exit("no interface is plugged in")
with serial.Serial(port, timeout=1) as s:
    for request in (b"\0", frame(0x01, 1, b"\x01"), frame(0x04, 2, b"UPDT")):
        s.write(request)
    answers = [s.read_until(b"\0") for _ in range(2)]
sys.exit(None if all(answers) else "the interface didn't answer")
