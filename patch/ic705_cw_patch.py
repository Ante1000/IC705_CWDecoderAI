#!/usr/bin/env python3
"""Build the CW decoder/sender firmware for the IC-705 (E140) from files you download yourself.

    python3 ic705_cw_patch.py 705E140.dat 705E140V1-10-0.dat

705E140.dat         Icom's original firmware 1.40 (from Icom's web site)
705E140V1-10-0.dat  made from it by BI1BIF's converter; its boot loader (slot A/B switching) is used
cwl6.8.8t11.patch          our code and the list of changed words; contains no Icom code

Python 3.8 or newer, nothing to install. Takes a minute or two.
"""
import argparse, hashlib, json, struct, sys, zlib
from pathlib import Path

START, END = 100, 10223716          # program group inside the .dat
BOOT = 0x10000                      # boot loader in front of the program
LIMIT = 0x218e94                    # end of the program area
BASE = 0x20005000                   # where the program runs
STOCK = "132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b"
BI1BIF = "c6713921af5f5f54be1f90463fab8a0fe7e715e9fb9f7f3086eb595cc56f2a9c"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def plain(dat):
    """Take the byte chain off the program group."""
    boot = bytearray(BOOT)
    prev = 0xFF
    for i in range(START + BOOT - 1, START - 1, -1):
        boot[i - START] = prev
        prev = ((dat[i] ^ prev) - i + 0x19) & 255
    out, prev = boot, boot[-1]
    for i in range(START + BOOT, END):
        prev = dat[i] ^ ((prev + i - 0x19) & 255)
        out.append(prev)
    return out


def unpack(stream, size):
    """LZSS: 4096 byte window, matches of 3-18 bytes."""
    ring, head, pos, out = bytearray(4096), 0xFEE, 0, bytearray()
    while len(out) < size:
        flags = stream[pos]
        pos += 1
        for bit in range(8):
            if flags >> bit & 1:
                run = stream[pos:pos + 1]
                pos += 1
                out += run
                ring[head] = run[0]
                head = (head + 1) & 0xFFF
            else:
                a, b = stream[pos], stream[pos + 1]
                pos += 2
                at = a | (b & 0xF0) << 4
                for _ in range((b & 15) + 3):
                    v = ring[at]
                    out.append(v)
                    ring[head] = v
                    at = (at + 1) & 0xFFF
                    head = (head + 1) & 0xFFF
            if len(out) >= size:
                break
    return bytes(out)


def pack(data):
    """The same LZSS with the shortest choice of matches."""
    n = len(data)
    last, prev = {}, [0] * n
    length, dist = bytearray(n + 1), [0] * (n + 1)
    for i in range(n - 2):
        key = data[i:i + 3]
        p = last.get(key, -1)
        best = where = 0
        top = min(18, n - i)
        while p >= 0 and i - p <= 4095:
            if not best or data[p:p + best + 1] == data[i:i + best + 1]:
                k = max(best, 3)
                while k < top and data[p + k] == data[i + k]:
                    k += 1
                if k > best:
                    best, where = k, i - p
                    if k == top:
                        break
            p = prev[p]
        prev[i] = last.get(key, -1)
        last[key] = i
        length[i], dist[i] = best, where
    cost, pick = [0] * (n + 1), bytearray(n + 1)
    for i in range(n - 1, -1, -1):
        c, k = cost[i + 1] + 9, 1
        for m in range(3, length[i] + 1):
            if cost[i + m] + 17 < c:
                c, k = cost[i + m] + 17, m
        cost[i], pick[i] = c, k
    out, i, bit, flag = bytearray(), 0, 8, 0
    while i < n:
        if bit == 8:
            flag, bit = len(out), 0
            out.append(0)
        k = pick[i]
        if k < 3:
            out[flag] |= 1 << bit
            out.append(data[i])
            i += 1
        else:
            at = (0xFEE + i - dist[i]) & 0xFFF
            out += bytes((at & 255, at >> 4 & 0xF0 | k - 3))
            i += k
        bit += 1
    return bytes(out)


def program(stock, info, blob):
    """Icom's program + our code + the changed words."""
    m = bytearray(stock)
    for at, size, off in info["pieces"]:            # our code
        m += bytes(at - BASE - len(m)) if at - BASE > len(m) else b""
        m[at - BASE:at - BASE + size] = blob[off:off + size]
    for to, frm, size in info["copies"]:            # tables that move: copied from your own file
        m[to - BASE:to - BASE + size] = stock[frm - BASE:frm - BASE + size]
    for at, off, size in info["fixes"]:             # changes inside the moved tables
        m[at - BASE:at - BASE + size] = blob[off:off + size]
    for at, was, new in info["words"]:
        if struct.unpack_from("<I", stock, at - BASE)[0] != was:
            sys.exit("Unexpected contents of the original program at %#x." % at)
        struct.pack_into("<I", m, at - BASE, new)
    return bytes(m)


def finish(base_dat, main):
    """Put the program into the .dat; also returns its checksum."""
    print("Packing the new program (this is the slow part) ...")
    z = pack(main)
    end = BOOT + 8 + len(z)
    if end > LIMIT:
        sys.exit("The program does not fit.")
    flash = plain(base_dat)
    flash[BOOT:end] = struct.pack("<II", len(z), len(main)) + z
    out, prev = bytearray(base_dat), flash[BOOT - 1]
    for i in range(BOOT, END - START):
        out[START + i] = flash[i] ^ ((prev + START + i - 0x19) & 255)
        prev = flash[i]
    out[END:END + 16] = hashlib.md5(out[START:END]).digest()
    return bytes(out), sha(out)


def build(stock_dat, base_dat, patch):
    if sha(stock_dat) != STOCK:
        sys.exit("The first file is not Icom's original 705E140.dat, version 1.40.")
    if sha(base_dat) != BI1BIF:
        sys.exit("The second file is not 705E140V1-10-0.dat made by BI1BIF's converter (v1.10.0).")
    size, = struct.unpack_from("<I", patch)
    info, blob = json.loads(patch[4:4 + size]), zlib.decompress(patch[4 + size:])
    print("Unpacking Icom's program ...")
    flash = plain(stock_dat)
    stored, full = struct.unpack_from("<II", flash, BOOT)
    main = program(unpack(flash[BOOT + 8:BOOT + 8 + stored], full), info, blob)
    if sha(main) != info["program"]:
        sys.exit("The patched program does not match its checksum.")
    out, digest = finish(base_dat, main)
    if digest != info["dat"]:
        sys.exit("The finished file does not match its checksum: nothing was written.")
    return out, info


def cli():
    here = Path(__file__).resolve().parent
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("icom", type=Path, help="Icom's 705E140.dat (1.40)")
    p.add_argument("bi1bif", type=Path, help="705E140V1-10-0.dat from BI1BIF's converter")
    p.add_argument("-p", "--patch", type=Path, default=here / "cwl6.8.8t11.patch")
    p.add_argument("-o", "--output", type=Path, help="default: 705E140CWL6.8.8t11.dat in this folder")
    a = p.parse_args()
    dat, info = build(a.icom.read_bytes(), a.bi1bif.read_bytes(), a.patch.read_bytes())
    to = a.output or Path(info["name"])
    to.write_bytes(dat)
    print("Done, checksum correct:", to)


if __name__ == "__main__":
    cli()
