"""Install BX, the BLE-MIDI central (firmware/src/ble/bx.h), into an FM-1 running a FELUCCA_BLE build of Clipper, over
USB-MIDI (the editor's SysEx, firmware/src/editor_bx.c, cmds 100..102). BX goes to its own flash (0xEA000..0xF8FFF);
the firmware's guard never lets this, or anything else, write the radio's calibration below it (0xE7000..0xE9FFF).

  bx_install.py [build/bx.bin] [--port NAME]

BX must come from the same build as the app on the FM-1 (bx.h build): after each firmware install, install its BX.
If GLO > BT was switched ON since the FM-1 was powered on, power it off and on first (rc 6).
Needs mido and a backend such as python-rtmidi.
"""
import argparse
import struct
import sys
import time
import zlib
from pathlib import Path

HDR = [0x7D, 0x46, 0x4C]
BX_MAGIC, BX_ABI, BX_SIZE = 0x31584243, 1, 0xF000
BEGIN, WRITE, END = 100, 101, 102
RC = {1: "arguments", 2: "erase", 3: "program", 4: "no BEGIN", 5: "not a BX of this firmware build",
      6: "BT was on since power-on: power the FM-1 off and on, then try again"}


def pack7(b):
    out = []
    for i in range(0, len(b), 7):
        g = b[i:i + 7]
        out.append(sum(((x >> 7) & 1) << j for j, x in enumerate(g)))
        out += [x & 0x7F for x in g]
    return out


def u21(v):
    return [v & 0x7F, (v >> 7) & 0x7F, (v >> 14) & 0x7F]


def check(bx):
    if len(bx) < 16 or len(bx) > BX_SIZE:
        sys.exit(f"{len(bx)} B: not a BX image (16..{BX_SIZE} B)")
    magic, size, crc, abi = struct.unpack_from("<IIII", bx)
    if magic != BX_MAGIC or abi != BX_ABI or size != len(bx) or zlib.crc32(bx[16:]) != crc:
        sys.exit("not a BX image of this version (magic, ABI, size or CRC)")


class Link:
    def __init__(self, port):
        try:
            import mido
        except ImportError:
            sys.exit("needs mido: pip install mido python-rtmidi")
        self.mido = mido

        def pick(names):
            if port:
                return [n for n in names if port in n]
            return [n for n in names if any(k in n for k in ("Clipper", "Felucca", "FM-1"))]
        outs, ins = pick(mido.get_output_names()), pick(mido.get_input_names())
        if not outs or not ins:
            sys.exit("no FM-1 MIDI port: connect the FM-1 (running Clipper) by USB, or give --port")
        self.o, self.i = mido.open_output(outs[0]), mido.open_input(ins[0])
        for _ in range(3):                          # (the first frame after opening a port can be lost)
            try:
                self.req(1, [], 1.0)
                break
            except TimeoutError:
                pass

    def req(self, cmd, args, timeout=5.0):
        for _ in self.i.iter_pending():
            pass
        self.o.send(self.mido.Message("sysex", data=HDR + [cmd] + list(args)))
        t0 = time.time()
        while time.time() - t0 < timeout:
            for m in self.i.iter_pending():
                if m.type == "sysex" and list(m.data[:4]) == HDR + [cmd]:
                    return list(m.data[4:])
            time.sleep(0.002)
        raise TimeoutError(f"no reply to cmd {cmd} (is this a FELUCCA_BLE build of Clipper?)")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("bx", nargs="?", default="build/bx.bin")
    ap.add_argument("--port")
    a = ap.parse_args()
    bx = Path(a.bx).read_bytes()
    check(bx)
    link = Link(a.port)
    rc = link.req(BEGIN, u21(len(bx)), 15.0)[0]
    if rc:
        sys.exit(f"BX_BEGIN: {RC.get(rc, rc)}")
    for off in range(0, len(bx), 256):
        r = link.req(WRITE, u21(off) + pack7(bx[off:off + 256]))
        if r[3]:
            sys.exit(f"BX_WRITE at {off:#x}: {RC.get(r[3], r[3])}")
        print(f"\r{off + 256 if off + 256 < len(bx) else len(bx)} / {len(bx)} B", end="", flush=True)
    print()
    rc = link.req(END, [])[0]
    if rc:
        sys.exit(f"BX_END: {RC.get(rc, rc)}")
    print("BX installed: GLO > BT > ON")


if __name__ == "__main__":
    main()
