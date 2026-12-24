#!/usr/bin/env python3
"""Identify a SNES ROM: copier header, LoROM/HiROM, internal header fields, hashes."""
import hashlib, sys

def load(path):
    data = open(path, "rb").read()
    copier = len(data) % 1024 == 512
    return (data[512:] if copier else data), copier

def score(rom, base):
    if len(rom) < base + 0x30:
        return -1
    s = 0
    chk = rom[base + 0x2E] | rom[base + 0x2F] << 8
    cmp_ = rom[base + 0x2C] | rom[base + 0x2D] << 8
    if chk ^ cmp_ == 0xFFFF: s += 4
    mode = rom[base + 0x25]
    if (base == 0x7FB0 and mode & 0xEF in (0x20,)) or (base == 0xFFB0 and mode & 0xEF in (0x21, 0x25)): s += 2
    if all(0x20 <= b < 0x7F or b >= 0xA0 for b in rom[base + 0x10:base + 0x25]): s += 1
    return s

def info(path):
    rom, copier = load(path)
    base = max((0x7FB0, 0xFFB0), key=lambda b: score(rom, b))
    h = rom[base:base + 0x50]
    return {
        "copier_header": copier,
        "mapping": "lorom" if base == 0x7FB0 else "hirom",
        "title": h[0x10:0x25].decode("shift_jis", "replace").rstrip(),
        "map_mode": h[0x25], "rom_type": h[0x26],
        "rom_size_kb": 1 << h[0x27], "sram_size_kb": (1 << h[0x28]) if h[0x28] else 0,
        "region": h[0x29], "developer": h[0x2A], "version": h[0x2B],
        "checksum": h[0x2E] | h[0x2F] << 8, "file_size": len(rom),
        "actual_checksum": sum(rom) & 0xFFFF,
        "sha1": hashlib.sha1(rom).hexdigest(),
    }

if __name__ == "__main__":
    for k, v in info(sys.argv[1] if len(sys.argv) > 1 else "baserom/baserom.sfc").items():
        print(f"{k:16} {hex(v) if isinstance(v, int) and not isinstance(v, bool) and k not in ('rom_size_kb','sram_size_kb','file_size') else v}")
