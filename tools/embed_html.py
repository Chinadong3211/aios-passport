#!/usr/bin/env python3
from pathlib import Path
root = Path(__file__).resolve().parent.parent
data = (root / 'main' / 'web_index.html').read_bytes()
with (root / 'main' / 'web_html.c').open('w') as f:
    f.write('// Generated from web_index.html\n#include <stddef.h>\nconst char web_index_html[] = {\n')
    for i in range(0, len(data), 16):
        f.write('  ' + ','.join('0x%02x' % b for b in data[i:i+16]) + ',\n')
    f.write('};\n')
    f.write('const size_t web_index_html_len = %d;\n' % len(data))
with (root / 'main' / 'web_html.h').open('w') as f:
    f.write('#pragma once\n#include <stddef.h>\nextern const char web_index_html[];\nextern const size_t web_index_html_len;\n')
print('embedded', len(data), 'bytes')
