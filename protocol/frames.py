"""Writes frames.txt: example frames of the USB protocol (Specification §6.1).

The firmware (firmware/interface/interface_test.cpp) and sde (crates/sharpdx-io)
both check their own encoder and decoder against it. This is a third one, kept
as plain as possible.    uv run --no-project protocol/frames.py
"""
from pathlib import Path


def crc(data):  # CRC-16/CCITT-FALSE
    c = 0xFFFF
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c


def cobs(data):
    out = b""
    parts = data.split(b"\0")
    for i, part in enumerate(parts):
        while len(part) >= 254:
            out += b"\xff" + part[:254]
            part = part[254:]
            if not part and i == len(parts) - 1:
                return out
        out += bytes([len(part) + 1]) + part
    return out


def frame(kind, number, body):
    raw = bytes([kind]) + number.to_bytes(2, "little") + body
    return cobs(raw + crc(raw).to_bytes(2, "little")) + b"\0"


assert crc(b"123456789") == 0x29B1
line = bytes.fromhex("484 54C4C302 0F0302031 3233".replace(" ", "")).ljust(24, b" ")
EXAMPLES = [
    ("HELLO, protocol 1", 0x01, 1, b"\x01"),
    ("its reply: protocol 1, firmware 0.1.0, hardware 1, no stores, a serial number", 0x81, 1,
     bytes.fromhex("00 01 000100 01 00 E6614C311B7A8F29")),
    ("LISTEN to the printer", 0x03, 2, b"\x01"),
    ("its reply", 0x83, 2, b"\x00"),
    ("PRINT, nothing dropped: a line HELLO 0O 123 as a PC-1403 sends it", 0x40, 0, bytes(4) + line + b"\x0d"),
    ("PRINT, 70000 bytes dropped before it", 0x40, 0x0100, (70000).to_bytes(4, "little") + b"\x0f"),
    ("an unknown request is refused with 19", 0xFE, 0xFFFF, b"\x19"),
    ("an empty body", 0x10, 3, b""),
    ("249 bytes and no 00: a COBS block of exactly 254", 0x41, 0x0101, b"\x55" * 249),
    ("250 bytes and no 00", 0x41, 0x0101, b"\x55" * 250),
    ("the longest body, no 00", 0x41, 0x0101, bytes(i % 255 + 1 for i in range(512))),
    ("the longest body, all 00", 0x41, 0, bytes(512)),
]
text = "# Written by frames.py. type id body frame, in hex; id as a number, - is an empty body\n"
for what, kind, number, body in EXAMPLES:
    text += f"# {what}\n{kind:02X} {number:04X} {body.hex().upper() or '-'} {frame(kind, number, body).hex().upper()}\n"
Path(__file__).with_name("frames.txt").write_text(text)
