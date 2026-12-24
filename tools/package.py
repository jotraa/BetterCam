#!/usr/bin/env python3
"""Makes the two release packages in dist/ from the built DLLs. Overwrites a package of the same version, deletes nothing."""
import os
import re
import struct
import zipfile
from pathlib import Path

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
at = lambda *p: os.path.join(root, *p)
v = dict(re.findall(r'#define BC_VER_(\w+) (\d+)', open(at('src', 'version.h')).read()))
version = '%(MAJOR)s.%(MINOR)s.%(PATCH)s' % v
os.makedirs(at('dist'), exist_ok=True)

for edition, dll, ini, machine in (('EnhancedEdition', at('build', 'winmm.dll'), at('BetterCamera.ini'), 0x8664),
                                   ('Diamond', at('build-diamond', 'winmm.dll'), at('src', 'diamond', 'BetterCamera.ini'), 0x14c)):
    d = open(dll, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    if struct.unpack_from('<H', d, pe + 4)[0] != machine:
        raise SystemExit('%s is not the right kind of DLL for %s' % (dll, edition))
    if version.encode('utf-16le') not in d:
        raise SystemExit('%s was not built as version %s' % (dll, version))
    # a DLL older than its source would ship without the last changes
    newer = [f.name for top in (at('src'), at('third_party')) for f in Path(top).rglob('*')
             if f.suffix in ('.cpp', '.c', '.h', '.S', '.def', '.rc') and f.stat().st_mtime > os.path.getmtime(dll)
             and (edition == 'Diamond' or 'diamond' not in f.parts)]
    if newer:
        raise SystemExit('%s is older than %s: build it again first' % (dll, ', '.join(newer)))
    out = at('dist', 'BetterCamera-%s-%s.zip' % (version, edition))
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for src, name in ((dll, 'winmm.dll'), (ini, 'BetterCamera.ini'), (at('README.md'), 'README.md'), (at('LICENSE'), 'LICENSE'),
                          (at('third_party', 'minhook', 'LICENSE.txt'), 'LICENSE-MinHook.txt')):
            z.write(src, name)
    print(out)
