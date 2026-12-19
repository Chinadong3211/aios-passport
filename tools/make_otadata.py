#!/usr/bin/env python3
"""Create an 8KB otadata image that selects slot A (ota_0, seq=1)."""
import struct, zlib, sys
from pathlib import Path

def crc32_le_idf(data):
    return zlib.crc32(data, 0xFFFFFFFF) & 0xFFFFFFFF

def make_slot_a():
    seq = 1
    entry = struct.pack('<I', seq) + b'\xff' * 20 + struct.pack('<I', 2)  # state=VALID
    crc = crc32_le_idf(struct.pack('<I', seq))
    entry += struct.pack('<I', crc)
    assert len(entry) == 32
    sector = entry + b'\xff' * (4096 - len(entry))
    return sector + b'\xff' * 4096

if __name__ == '__main__':
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('otadata-slot-a.bin')
    out.write_bytes(make_slot_a())
    print(f'wrote {out} ({out.stat().st_size} bytes)')
