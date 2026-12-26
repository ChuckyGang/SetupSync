#!/usr/bin/env python3
"""The Amiga program (out/SetupSync, 68000) under vamos: two machines and a
master, and the results against what the Linux build makes of the same files."""
import os, sys, shutil, subprocess, tempfile, runpy
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import ssformat
W = tempfile.mkdtemp(prefix='ssami-'); HOST = HERE + '/../host/setupsync'
def patch():
    """vamos lacks something SetupSync's Info() call needs; run it with that filled in."""
    return ("import sys\nfrom amitools.vamos.lib.dos.Lock import Lock\nLock.find_volume_node = lambda s, d: 0\n"
            "from amitools.tools.vamos import main\nsys.exit(main())\n")
open(W + '/v.py', 'w').write(patch())
def py():
    return open(shutil.which('vamos')).readline()[2:].strip()
def ami(m, *args, ok=(0,)):
    c = [py(), W + '/v.py', '-q', '-C', '68000', '-m', '8192', '-V', 'sys:' + W + '/' + m, '-V', 'nas:' + W + '/nas', '-V', 'new:' + W + '/new',
         '-V', 'code:' + HERE + '/../out', '-a', 'T:sys:T', '--', 'code:SetupSync', *args]
    p = subprocess.run(c, capture_output=True, timeout=300, cwd=W)
    out = (p.stdout + p.stderr).decode('latin-1')
    assert p.returncode in ok, (args, p.returncode, out[-3000:]); return out
def put(p, d):
    os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(d)
def tree(m):
    r = {}
    for d, ds, fs in os.walk(W + '/' + m):
        ds[:] = [x for x in ds if x not in ('SetupSync', 'T')]
        for f in fs: r[os.path.relpath(d + '/' + f, W + '/' + m)] = open(d + '/' + f, 'rb').read()
    return r
for m in ('a', 'b'):
    put(W + '/' + m + '/T/x', b''); put(W + '/' + m + '/c/Dir', b'dir' * 40000); put(W + '/' + m + '/libs/one.library', os.urandom(0) + b'1'); put(W + '/' + m + '/Old/file', b'old'); put(W + '/' + m + '/libs/version.library', b'..version 40.42 (18.2.94)..')
os.makedirs(W + '/nas'); os.makedirs(W + '/new')
print(ami('a', 'PUBLISH', 'YES', 'MASTER=nas:', 'MACHINE=A', 'COMMENT=first'))
h, recs = ssformat.catalog(W + '/nas/Revs/r000001.cat')
assert {r['path']: ssformat.data(W + '/nas', r) for r in recs if r['type'] == 1} == tree('a'), recs
assert 'is good' in subprocess.run([HOST, 'VERIFY', 'SYS=' + W, 'MASTER=' + W + '/nas'], capture_output=True, text=True).stdout
print(ami('b', 'SETUP', 'MACHINE=B', 'MASTER=nas:', 'DESCRIPTION=second', 'NEVER=Tools/Own', 'SYNC=AHI')); print(ami('b', 'UPDATE', 'YES'))
os.remove(W + '/a/Old/file'); os.rmdir(W + '/a/Old'); put(W + '/a/c/Dir', b'new dir'); put(W + '/a/Tools/Thing/thing', b'thing' * 99)
print(ami('a', 'PUBLISH', 'YES', 'MANYDELETES', 'MASTER=nas:', 'MACHINE=A'))
before = tree('b'); print(ami('b', 'UPDATE', 'YES', 'MANYDELETES', 'MASTER=nas:')); assert tree('b') == tree('a'), (tree('b').keys(), tree('a').keys())
s_ = [x for x in os.listdir(W + '/b') if x.lower() == 's'][0]; os.rename(W + '/b/' + s_ + '/SetupSync', W + '/b/SetupSync-Data')      # where it was before
ami('b', 'ROLLBACK=1', 'YES', 'MANYDELETES', 'MASTER=nas:'); assert os.path.exists(W + '/b/Old/file') and not os.path.exists(W + '/b/Tools/Thing'); ami('b', 'UPDATE', 'YES', 'MANYDELETES', 'MASTER=nas:'); assert tree('b') == tree('a')
print(ami('b', 'STATUS', 'MASTER=nas:')); assert not os.path.exists(W + '/b/SetupSync-Data') and os.path.exists(W + '/b/' + s_ + '/SetupSync/Machine'); print(ami('b', 'UNDO')); assert tree('b') == before
print(ami('b', 'HISTORY', 'MASTER=nas:')); print(ami('b', 'HELP', ok=(5,))[:300])
put(W + '/a/s/Startup-Sequence', b'boot'); put(W + '/a/WBStartup/x', b'x'); print(ami('a', 'PUBLISH', 'STARTER', 'YES'))
print(ami('b', 'DEPLOY', 'TO=new:', 'YES', 'MASTER=nas:', 'MACHINE=New')); low = lambda t: {k.lower(): v for k, v in t.items()}; assert low(tree('new')) == low(tree('a')), (tree('new').keys(), tree('a').keys())
assert 'is not empty' in ami('b', 'DEPLOY', 'TO=new:', 'YES', 'MASTER=nas:', 'MACHINE=New2', ok=(10,)); assert '0 to publish, 0 to fetch' in ami('b', 'STATUS', 'SYS=new:')
# startup files, line by line
us = b'; User-Startup\nIf EXISTS SYS:Tools\n  Path SYS:Tools ADD\nEndIf\nAssign One: SYS:One\n'
for m in ('a', 'b'): put(W + '/' + m + '/s/User-Startup', us + (b'Assign Mine: Work:\n' if m == 'b' else b''))
ami('b', 'UPDATE', 'YES', 'MANYDELETES', ok=(0, 5)); ami('a', 'PUBLISH', 'YES'); ami('b', 'UPDATE', 'YES', ok=(0, 5))
put(W + '/a/s/User-Startup', us.replace(b'Assign One', b';BEGIN New\nAssign New: SYS:New\n;END New\nAssign One') + b'Tool >NIL:\n')
print(ami('a', 'PUBLISH', 'YES')); print(ami('b', 'UPDATE', 'YES', ok=(0, 5)))
got = open(W + '/b/s/User-Startup', 'rb').read(); print(got.decode())
assert got == us.replace(b'Assign One', b';BEGIN New\nAssign New: SYS:New\n;END New\nAssign One') + b'Assign Mine: Work:\nTool >NIL:\n'
ami('b', 'UNDO'); assert open(W + '/b/s/User-Startup', 'rb').read() == us + b'Assign Mine: Work:\n'
# a kit: made on b, installed on a new machine
shutil.rmtree(W + '/new'); os.makedirs(W + '/new'); ami('b', 'UPDATE', 'YES', 'CONFLICT=MASTER', 'MANYDELETES', ok=(0, 5)); print(ami('b', 'PUBLISH', 'GROUND', 'YES'))
put(W + '/b/P96/Prefs', b'prefs' * 99); put(W + '/b/libs/p96.library', b'p96'); put(W + '/b/s/User-Startup', open(W + '/b/s/User-Startup', 'rb').read() + b'P96Mode\n')
print(ami('b', 'PACK=RTG', 'YES')); print(ami('b', 'PACKS')); assert '0 to publish, 0 to fetch' in ami('b', 'STATUS')
print(ami('a', 'DEPLOY', 'TO=new:', 'YES', 'MASTER=nas:', 'MACHINE=New3', 'INSTALLPACK=RTG')); assert low(tree('new')) == low(tree('b')), (tree('new').keys(), tree('b').keys())
assert b';NOSYNC\nP96Mode\n;ENDNOSYNC\n' in low(tree('new'))['s/user-startup'] and '0 to publish, 0 to fetch' in ami('b', 'STATUS', 'SYS=new:')
shutil.rmtree(W); print('ok   the Amiga program under vamos')
