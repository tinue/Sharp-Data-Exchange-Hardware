"""The port code against the ROMs of the PC-1261 and the PC-1251, run by the emulator sc61box.

PYTHONPATH=<sc61box> SC61BOX_ROM=<folder with cpu-1260.rom, bas-1260.rom, cpu-1251.rom, bas-1251.rom> \\
    uv run --no-project --with pygame-ce --with pillow python firmware/bringup/rom_test.py <port library>
"""
import ctypes
import sys
import types

from sc61box.autotype import Typer
from sc61box.lcdtext import lcd_text
from sc61box.machine import CLOCK, new_machine

port = ctypes.CDLL(sys.argv[1])
port.lines.argtypes = [ctypes.c_uint64, ctypes.c_int, ctypes.c_int, ctypes.c_int]
base = 0   # one port for all machines: its time goes on, as when Sharps are exchanged


def connect(m):
    start = base

    def show():
        # IB5, IB6 = SEL1, SEL2; FO1 = BUSY; FO2 = DOUT; the control port's b4-b6 = 001: XOUT high
        data = (m.pb >> 4 & 3) | (m.pf >> 1 & 1) << 2
        port.lines(start + m.cpu.cycles * 1_000_000 // CLOCK, m.pf & 1, m.pc_out >> 4 & 7 == 1, data)

    old_b, old_in, old_f, old_c = m.out_b, m.in_b, m.out_f, m.out_c

    def out_b(self, v): old_b(v), show()
    def out_f(self, v): old_f(v), show()
    def out_c(self, v): old_c(v), show()

    def in_b(self):
        show()
        # DIN low, ACK the port's; the Sharp reads the other lines as it drives them
        return old_in() & 0x3F | (0x40 if port.ack() else 0)

    for f in (out_b, out_f, out_c, in_b):
        setattr(m, f.__name__, types.MethodType(f, m))


def taken():
    codes, others = [], []
    while (e := port.event()) >= 0:
        (codes if e >> 8 == 1 else others).append(e & 255 if e >> 8 == 1 else (e >> 8, e & 255))
    return bytes(codes), others


def run(model, text, seconds=3.0, mode=None):
    if mode:
        typer.add_mode(mode)
    typer.add_text(text)
    while typer.busy:
        typer.step()
        m.run(CLOCK // 200)
    cassette = False
    for _ in range(int(seconds * 100)):
        m.run(CLOCK // 100)
        cassette |= bool(port.cassette())
    codes, others = taken()
    lost = [v for k, v in others if k == 2]
    print(f"{model} {text.strip()!r:44} {codes!r}{f'  lost {lost}' if lost else ''}"
          f"{'  cassette' if cassette else ''}  LCD {lcd_text(m).split()}")
    assert not lost
    return codes, cassette


for model in ("1261", "1251"):
    m = new_machine(model)
    connect(m)
    m.run(CLOCK * 2)
    typer = Typer(m)
    line = lambda s: s.encode().replace(b"O", b"\x01").replace(b"0", b"\xf0").replace(b"\x01", b"0").ljust(24) + b"\r"
    run(model, "NEW\n", mode="PRO")
    run(model, '10 LPRINT "HELLO 0O 123"\n')
    run(model, '20 LPRINT "ABCDEFGHIJKLMNOPQRSTUVWX"\n')
    codes, _ = run(model, "LLIST\n", 6)
    assert codes.count(b"\r") >= 2 and b"HELL0 \xf00 123" in codes, codes
    codes, _ = run(model, "RUN\n", 6, mode="RUN")
    assert codes == line("HELLO 0O 123") + line("ABCDEFGHIJKLMNOPQRSTUVWX"), codes
    _, on = run(model, 'CSAVE "A"\n', 25)
    assert on and not port.cassette()
    base += m.cpu.cycles * 1_000_000 // CLOCK + 1_000_000
print("ok")
