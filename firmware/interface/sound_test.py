"""Starts and stops playing and recording 60 times, overlapping, on the plugged-in interface.
With the SOUND_LOOP build the tone must come back each time, with the normal one there must be
silence. TinyUSB 0.18 used to hang at the second start (sound_card.cpp).
uv run --with pyserial --with sounddevice --with numpy firmware/interface/sound_test.py"""
import sys
import time
from pathlib import Path

import numpy as np
import serial
import sounddevice as sd
from serial.tools import list_ports

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "protocol"))
from frames import frame

RATE, TIMES = 48000, 60
device = next((i for i, d in enumerate(sd.query_devices()) if "Calc-U Audio" in d["name"]), None)
if device is None:
    sys.exit("no interface is plugged in")
heard = 0
for i in range(TIMES):
    at, got = 0, []

    def tone(out, frames, _time, _status):
        global at
        out[:, 0] = 0.5 * np.sin(2 * np.pi * 2000 * (at + np.arange(frames)) / RATE)
        at += frames

    play = sd.OutputStream(device=device, samplerate=RATE, channels=1, callback=tone)
    record = sd.InputStream(device=device, samplerate=RATE, channels=1, callback=lambda d, *_: got.append(d.copy()))
    for s in (play, record) if i % 2 else (record, play):
        s.start()
    time.sleep(0.35)
    for s in (play, record) if i % 4 < 2 else (record, play):
        s.stop()
    play.close()
    record.close()
    heard += bool(np.abs(np.concatenate(got)).max() > 0.4)
port = next(p.device for p in list_ports.comports() if (p.vid, p.pid) == (0x1209, 0x0001))
with serial.Serial(port, timeout=1) as s:
    s.write(b"\0" + frame(0x01, 1, b"\x01"))
    answered = s.read_until(b"\0").endswith(b"\0")
print(f"the tone came back {heard} of {TIMES} times; the serial port {'answers' if answered else 'DOES NOT ANSWER'}")
sys.exit(not answered or heard not in (0, TIMES))
