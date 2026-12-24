#!/usr/bin/env python3
"""Does a package contain anything of the ROM?   packaging/rom_check.py rom file...

Fails if 32 bytes in a row of any file inside the archives (or of the plain files) also occur in the ROM. Files are also
looked at as if their bytes were spread out to 16 or 32 bits (a table of the ROM as C ints). Runs that are blank but for
fewer than 8 bytes, a few repeated bytes or patterns, or count up or down in even steps are nobody's data and are allowed.
Compressed or converted data (an umihara.pak) would not be recognised by this, so make_packages.py also has a list of the
files that may be in a package."""
import sys, tarfile, zipfile, zlib

RUN = 32
BLANK = 8            # fewer bytes than this that differ from the commonest one: as good as blank (zeros between two numbers)
PLAIN = 10           # deflates to this or less: FF 00 FF 00..., 4 4 4 4 5 5 5 5... (half of the ROM's runs need 32 or more)


def trivial(run):
    if len(run) - max(map(run.count, set(run))) < BLANK or len(zlib.compress(run, 9)) - 8 <= PLAIN:
        return True
    for k in (1, 2, 4):                               # ramps of bytes, words...
        for start in range(k):
            lane = run[start::k]
            if len({(b - a) & 0xFF for a, b in zip(lane, lane[1:])}) > 1:
                break
        else:
            return True
    return False


class Rom:
    def __init__(self, data):
        self.data = data
        self.runs = {data[i:i + RUN] for i in range(len(data) - RUN + 1)}

    def find(self, data):
        """offsets (in data, in the ROM, length) of common runs that count"""
        found, end, runs = [], 0, self.runs
        for i in range(len(data) - RUN + 1):
            if data[i:i + RUN] in runs and i >= end and not trivial(data[i:i + RUN]):
                at, end = self.data.find(data[i:i + RUN]), i + RUN
                while end < len(data) and data[i:end + 1] == self.data[at:at + end + 1 - i]:
                    end += 1
                found.append((i, at, end - i))
        return found


def views(data):
    yield "", data
    for phase in range(2):
        yield " (every 2nd byte from %d)" % phase, data[phase::2]
    for phase in range(4):
        yield " (every 4th byte from %d)" % phase, data[phase::4]
    for phase in range(0, 4, 2):
        n = len(data[phase + 1::4])
        words = bytearray(2 * n)
        words[0::2], words[1::2] = data[phase::4][:n], data[phase + 1::4]
        yield " (every 2nd word from %d)" % phase, bytes(words)


def contents(path):
    if path.endswith(".zip"):
        with zipfile.ZipFile(path) as z:
            for n in z.namelist():
                yield path + ":" + n, z.read(n)
    elif path.endswith((".tar.gz", ".tgz")):
        with tarfile.open(path) as t:
            for m in t:
                if m.isfile():
                    yield path + ":" + m.name, t.extractfile(m).read()
    else:
        yield path, open(path, "rb").read()


def check(rom, paths, tell=print):
    ok = True
    for path in paths:
        for name, data in contents(path):
            for how, view in views(data):
                for a, b, n in rom.find(view)[:20]:
                    ok = False
                    tell("ROM DATA in %s%s: %d bytes at $%X are ROM offset $%X: %s..." % (name, how, n, a, b, view[a:a + 16].hex(" ")))
    return ok


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    good = check(Rom(open(sys.argv[1], "rb").read()), sys.argv[2:])
    print("no ROM data found" if good else "ROM data found")
    sys.exit(0 if good else 1)
