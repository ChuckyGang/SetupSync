#!/usr/bin/env python3
"""The files taken from AmiBackup must stay the same in both projects."""
import os, sys
here = os.path.dirname(os.path.abspath(__file__))
ab = os.environ.get('AMIBACKUP', os.path.join(here, '..', '..', 'AmiBackup'))
if not os.path.isdir(ab): print('skip  AmiBackup is not here'); sys.exit(0)
pairs = [('src/common/' + n, 'src/' + n) for n in sorted(os.listdir(here + '/../src/common'))]
pairs += [('host/' + n, 'host/' + n) for n in ('amiga_compat.h', 'plat_host.c', 'amiga_shim.c', 'host_rdargs.c')]
bad = [a for a, b in pairs if open(os.path.join(here, '..', a), 'rb').read() != open(os.path.join(ab, b), 'rb').read()]
for a in bad: print('DIFFERS from AmiBackup:', a)
print('%d shared files, %d differ' % (len(pairs), len(bad)))
sys.exit(bool(bad))
