#!/usr/bin/env python3
"""Pack a directory into an uncompressed .wo (ZIP_STORED) package.
Usage: make_wo.py <source_dir> <output.wo>
The directory must contain olp.sc with an AIPASSPORT declaration; the installer
on the device performs the authoritative validation."""
import sys, zipfile, os
from pathlib import Path

def main():
    if len(sys.argv) != 3:
        print('usage: make_wo.py <source_dir> <output.wo>'); return 2
    src = Path(sys.argv[1]); out = Path(sys.argv[2])
    with zipfile.ZipFile(out, 'w', compression=zipfile.ZIP_STORED) as z:
        for root, dirs, files in os.walk(src):
            dirs.sort(); files.sort()
            for fn in files:
                p = Path(root) / fn
                arc = p.relative_to(src).as_posix()
                z.write(p, arc)
    print(f'wrote {out} ({out.stat().st_size} bytes)')
    return 0

if __name__ == '__main__':
    sys.exit(main())
