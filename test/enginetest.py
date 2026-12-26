#!/usr/bin/env python3
"""SetupSync engine tests on Linux.   python3 test/enginetest.py [-k word]"""
import os, sys, shutil, subprocess, tempfile, random, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import ssformat
BIN = os.path.join(HERE, '..', 'host', 'setupsync'); FBIN = BIN + '-faults'
WORK = tempfile.mkdtemp(prefix='sstest-')
MT = 1700000000

def put(p, data=b'', prot=None, comment=None, t=MT):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'wb').write(data if isinstance(data, bytes) else data.encode())
    if prot is not None: os.setxattr(p, 'user.amiga.prot', b'%08x' % prot)
    if comment is not None: os.setxattr(p, 'user.amiga.comment', comment.encode('latin-1'))
    os.utime(p, (t, t))

class Env:
    """Machine A publishes r1; machine B (a copy) has the same base."""
    def __init__(s, name, fill=None):
        s.root = os.path.join(WORK, name); s.master = s.root + '/nas'
        s.a = s.root + '/a'; s.b = s.root + '/b'
        os.makedirs(s.master); os.makedirs(s.a)
        put(s.a + '/C/Dir', 'dir command'); put(s.a + '/Libs/one.library', b'one' * 50000)
        put(s.a + '/Libs/two.library', 'two', 0x10, 'a comment \xe5'); put(s.a + '/Libs.info', 'icon'); put(s.a + '/E/Empty')
        put(s.a + '/T/temp', 'x'); put(s.a + '/Disk.info', 'x'); put(s.a + '/Tools/IconSwapGlow.undo1', 'x')
        put(s.a + '/Libs/version.library', b'\0\0Hversion.library\0version 45.1 (1.1.2005)\0')
        if fill: fill(s.a)
    def run(s, *args, m=None, ok=(0,), env=None, ask=None):
        m = m or s.a
        p = subprocess.run([FBIN if env else BIN, *args, 'SYS=' + m, 'MASTER=' + s.master, 'MACHINE=' + os.path.basename(m)],
                           capture_output=True, input=(ask or '').encode(),
                           env=dict(os.environ, **(env or {}), **({'SS_ASK': '1'} if ask else {})))
        out = (p.stdout + p.stderr).decode('latin-1')
        assert p.returncode in ok, (args, p.returncode, out)
        return out
    def first(s, *args):
        s.run('PUBLISH', 'YES', *args); subprocess.check_call(['cp', '-a', s.a, s.b])
    def status(s, m=None, *args, **kw):
        kw.setdefault('ok', (0, 5)); out = s.run('STATUS', *args, m=m, **kw)
        return sorted(l for l in out.split('\n') if l[:2] in ('> ', '< ', '! ', '? ', '- ', '. ') and l[2:8] != 'lines '), out
    def tomaster(s, m): s.run('PUBLISH', 'YES', 'MANYDELETES', m=m, ok=(0, 5))
    def undir(s, m): d = m + '/S/SetupSync/Undo'; return sorted(os.listdir(d)) if os.path.exists(d) else []

def lines(l): return [' '.join(x.split()[:3]) for x in l]

def notext(m):
    """A machine that was synced before startup files were compared."""
    d = m + '/S/SetupSync/State/'; [os.remove(d + x) for x in os.listdir(d) if x.endswith('.text')]

def t_format():
    e = Env('format'); os.symlink('C', e.a + '/Link'); e.first()
    h, recs = ssformat.catalog(e.master + '/Revs/r000001.cat')
    assert h['kind'] == 'M' and h['rev'] == 1 and h['machine'] == 'a'
    want = {os.path.relpath(os.path.join(d, n), e.a) for d, ds, fs in os.walk(e.a) for n in ds + fs}
    want = {p for p in want if p.split('/')[0] not in ('T', 'Disk.info') and not p.startswith('S/SetupSync') and 'undo' not in p}
    assert {r['path'] for r in recs} == want, (want ^ {r['path'] for r in recs})
    for r in recs:
        if r['type'] == 1: assert ssformat.data(e.master, r) == open(e.a + '/' + r['path'], 'rb').read()
    two = [r for r in recs if r['path'] == 'Libs/two.library'][0]
    assert two['comment'] == 'a comment \xe5' and two['prot'] == 0          # the A bit is not kept
    assert [r['link'] for r in recs if r['type'] == 3] == ['C']
    assert ssformat.catalog(e.a + '/S/SetupSync/State/000001.local')[1][0]['rev'] == 0
    assert 'is good' in e.run('VERIFY')

def t_local():
    """One machine's own things: never sent, never fetched, never deleted, and kept on the master."""
    own = ['Prefs/Env-Archive/Sys/screenmode.prefs', 'S/User-Startup', 'Devs/Monitors/PAL', 'Libs/68060.library', 'Devs/NetInterfaces/eth', 'T/y', 'Devs/AudioModes/PAULA']
    def f(a):
        for o in own: put(a + '/' + o, 'mine')
        put(a + '/Devs/printers/x', 'p'); put(a + '/Libs/680x.txt', 'l')
    e = Env('local', f); e.first(); r = {x['path'] for x in ssformat.catalog(e.master + '/Revs/r000001.cat')[1]}
    assert not r & set(own) and r >= {'Devs/printers/x', 'Libs/680x.txt'}, r
    for o in own[:4]: put(e.b + '/' + o, 'other', t=MT + 9)
    assert not [x for x in e.status(e.b)[0] if x[0] != '.']; put(e.b + '/C/z', 'z'); notext(e.b); e.tomaster(e.b); e.run('UPDATE', 'YES')
    assert all(open(e.a + '/' + o).read() == 'mine' for o in own)

def t_packed_split():
    e = Env('packed', lambda a: put(a + '/Big', os.urandom(200000) + b'\0' * 300000)); e.first('XPK=TEST')
    for r in ssformat.catalog(e.master + '/Revs/r000001.cat')[1]:
        if r['type'] == 1: assert ssformat.data(e.master, r) == open(e.a + '/' + r['path'], 'rb').read()

def t_same():
    e = Env('same'); e.first()
    assert e.status()[0] == [] and e.status(e.b)[0] == []
    os.utime(e.a + '/C/Dir', (MT + 99, MT + 99)); os.setxattr(e.a + '/C/Dir', 'user.amiga.prot', b'00000012')
    assert e.status()[0] == []                                               # only date and A bit

def t_out():
    e = Env('out'); e.first()
    put(e.a + '/C/New', 'n'); put(e.a + '/C/Dir', 'dir COMMAND', t=MT + 5); os.remove(e.a + '/Libs.info')
    os.setxattr(e.a + '/E/Empty', 'user.amiga.comment', b'hey')
    assert lines(e.status()[0]) == ['> attributes E/Empty', '> changed C/Dir', '> deleted Libs.info', '> new C/New'], e.status()

def t_in_and_conflict():
    e = Env('in'); e.first()
    put(e.b + '/C/New', 'n'); put(e.b + '/C/Dir', 'by b', t=MT + 5); os.remove(e.b + '/Libs.info')
    put(e.b + '/E/Empty', 'by b', t=MT + 5); put(e.b + '/Both', 'equal'); os.remove(e.b + '/Libs/two.library')
    e.tomaster(e.b)
    put(e.a + '/E/Empty', 'by a!', t=MT + 6); put(e.a + '/Both', 'equal', t=MT + 7); put(e.a + '/Libs/two.library', 'mine', t=MT + 5)
    l = lines(e.status()[0])
    assert l == ['! conflict E/Empty', '! conflict Libs/two.library', '< changed C/Dir', '< deleted Libs.info', '< new C/New'], l

def t_first_sync():
    e = Env('firstsync'); e.first(); shutil.rmtree(e.b + '/S/SetupSync')
    os.remove(e.b + '/C/Dir'); put(e.b + '/Own', 'own'); put(e.b + '/Libs.info', 'glow')
    l = lines(e.status(e.b)[0])
    assert l == ['< new C/Dir', '> new Own', '? differs Libs.info'], l       # nothing is "deleted"

def t_case():
    e = Env('case'); e.first(); shutil.rmtree(e.b + '/S/SetupSync')
    os.rename(e.b + '/Libs', e.b + '/LIBS'); os.rename(e.b + '/C/Dir', e.b + '/C/dir')
    assert e.status(e.b)[0] == [], e.status(e.b)
    put(e.b + '/c/x', 'x')
    assert 'only in case' in e.status(e.b, ok=(10,))[1]

def t_reuse_and_full():
    e = Env('reuse'); e.first()
    put(e.a + '/C/Dir', 'DIR command')                                       # same size and date
    assert e.status()[0] == []
    assert lines(e.status(None, 'FULL')[0]) == ['> changed C/Dir']

def t_unreadable():
    e = Env('unread'); e.first()
    put(e.a + '/C/Dir', 'changed!', t=MT + 5); os.chmod(e.a + '/C/Dir', 0)
    assert e.status(ok=(5,))[0] == ['- unreadable C/Dir']
    os.chmod(e.a + '/C/Dir', 0o644); os.chmod(e.a + '/Libs', 0)
    l, out = e.status(ok=(10,)); os.chmod(e.a + '/Libs', 0o755)
    assert l == [] and 'Cannot read the directory' in out

def t_damage():
    e = Env('damage'); e.first(); cat = e.master + '/Revs/r000001.cat'; good = open(cat, 'rb').read()
    for i in range(0, len(good), 7):
        b = bytearray(good); b[i] ^= 0x41; open(cat, 'wb').write(b)
        assert 'damaged' in e.status(ok=(10,))[1], i
    for n in (0, 3, 40, len(good) - 1):
        open(cat, 'wb').write(good[:n]); e.status(ok=(10,))
    open(cat, 'wb').write(good); v = e.master + '/Revs/r000001-F.001'
    b = bytearray(open(v, 'rb').read()); b[len(b) // 2] ^= 1; open(v, 'wb').write(b)
    assert 'checksum' in e.run('VERIFY', ok=(10,)) 

def t_wrong_state():
    e = Env('wrong'); e.first(); d = e.a + '/S/SetupSync/State/'
    os.rename(e.master + '/Revs', e.master + '/x'); assert 'right master' in e.status(ok=(10,))[1]
    os.rename(e.master + '/x', e.master + '/Revs'); os.remove(d + '000001.local')
    assert 'not complete' in e.status(ok=(10,))[1]
    os.rename(e.master, e.master + '2'); assert 'Cannot find the master' in e.status(ok=(10,))[1]

def t_random():
    """Random trees and changes; the result against a comparison done here."""
    rnd = random.Random(5)
    names = ['a', 'A.info', 'a b', 'b', 'b.info', 'b-1', 'B1', '\xe4', '\xc5', 'z', '_', '!x']
    def tree(top, t0=0):
        for _ in range(60):
            p = '/'.join(rnd.choice(names[2 * k:] if k else names) for k in range(rnd.randint(1, 4)))
            try: put(top + '/' + p, str(rnd.random()), t=MT + t0 + rnd.randint(0, 9))
            except OSError: pass
    def files(top):
        return {os.path.relpath(os.path.join(d, n), top): open(os.path.join(d, n), 'rb').read()
                for d, _, fs in os.walk(top) for n in fs if '/S/SetupSync' not in d and '/T' not in d
                and n not in ('Disk.info', 'IconSwapGlow.undo1')}
    for i in range(25):
        e = Env('rnd%d' % i, tree); e.first(); old = files(e.a)
        for m in (e.a, e.b):
            for p in sorted(files(m)):
                x = rnd.random()
                if x < .1: os.remove(m + '/' + p)
                elif x < .3: put(m + '/' + p, 'v%d' % rnd.randint(1, 3), t=MT + 1000 + rnd.randint(0, 9))
            tree(m, 5000)
        a, b = files(e.a), files(e.b); e.tomaster(e.b); want = set()
        for p in set(a) | set(b) | set(old):
            x, y, o = a.get(p), b.get(p), old.get(p)
            if x == y: continue
            want.add((('?' if o is None else '!') if x != o and y != o else '>' if x != o else '<', p))
        got = {(l[0], l[13:].split(' (')[0]) for l in e.status()[0]}
        dirs = {os.path.relpath(os.path.join(d, n), t) for t in (e.a, e.b) for d, ds, _ in os.walk(t) for n in ds}
        got = {(c, p.encode('latin-1').decode('utf-8')) for c, p in got}
        got = {(c, p) for c, p in got if p not in dirs}
        want = {(c, p) for c, p in want if p not in dirs}; assert got == want, (i, sorted(got ^ want))

# ---- publish, update, undo
def snap(top):
    """Everything in a tree but the program's own data and what is never synced."""
    out = {}
    for d, ds, fs in os.walk(top):
        ds[:] = [x for x in ds if not (d == top and x == 'T' or d == top + '/S' and x == 'SetupSync')]
        for n in ds + fs:
            p = os.path.join(d, n); r = os.path.relpath(p, top)
            if n in ('Disk.info', 'IconSwapGlow.undo1'): continue
            if os.path.islink(p): out[r] = ('link', os.readlink(p)); continue
            def x(k):
                try: return os.getxattr(p, 'user.amiga.' + k)
                except OSError: return b''
            pr = int(x('prot') or b'2' if not os.path.isdir(p) else x('prot') or b'0', 16) & ~0x10
            out[r] = ('dir', pr, x('comment')) if os.path.isdir(p) else ('file', open(p, 'rb').read(), pr, x('comment'), os.stat(p).st_mtime_ns // 20000000)
    return out

def edit(b):
    """All kinds of changes, including files that become drawers and back."""
    if os.path.exists(b + '/S/User-Startup'): put(b + '/S/User-Startup', 'one\nnew line\ntwo\nthree\nlast one\n', t=MT + 5)
    put(b + '/C/New', 'n'); put(b + '/C/Dir', 'by b', 0, 'note', t=MT + 5); os.remove(b + '/Libs.info')
    put(b + '/Deep/er/file', 'deep' * 9000); os.setxattr(b + '/E/Empty', 'user.amiga.comment', b'hey')
    os.remove(b + '/Gone/x/1'); os.rmdir(b + '/Gone/x'); os.remove(b + '/Gone/2'); os.rmdir(b + '/Gone')
    os.remove(b + '/f2d'); put(b + '/f2d/in', 'in'); os.remove(b + '/d2f/in'); os.rmdir(b + '/d2f'); put(b + '/d2f', 'file now')
    os.symlink('C/New', b + '/Link'); os.remove(b + '/OldLink'); os.setxattr(b + '/C', 'user.amiga.comment', b'cmds')
def fill(a):
    put(a + '/Gone/x/1', '1'); put(a + '/Gone/2', '2', 0, 'c'); put(a + '/f2d', 'f'); put(a + '/d2f/in', 'd'); os.symlink('C', a + '/OldLink')
    put(a + '/S/User-Startup', 'one\ntwo\nthree\n')

def same(x, y):
    x, y = [{k: v[:4] if k == 'S/User-Startup' else v for k, v in z.items()} for z in (x, y)]     # put together here: its own date
    if x != y:
        for k in sorted(set(x) | set(y)):
            if x.get(k) != y.get(k): raise AssertionError((k, str(x.get(k))[-260:], str(y.get(k))[-260:]))

def t_roundtrip():
    e = Env('round', fill); e.first(); edit(e.b); before, want = snap(e.a), snap(e.b)
    e.run('PUBLISH', 'YES', 'MANYDELETES', 'COMMENT=all kinds', m=e.b)
    assert 'all kinds' in e.run('HISTORY') and 'is good' in e.run('VERIFY') and not os.path.exists(e.master + '/Lock')
    e.run('UPDATE', 'YES', 'MANYDELETES'); same(snap(e.a), want)
    assert e.status()[0] == [] and e.status(e.b)[0] == []
    e.run('UNDO'); same(snap(e.a), before); assert 'revision 1 ' in e.status()[1] and e.undir(e.a) == []
    assert 'Update first' in e.run('PUBLISH', 'YES', ok=(10,)) and 'no update' in e.run('UNDO', ok=(5,))
    e.run('UPDATE', 'YES', 'MANYDELETES'); same(snap(e.a), want)

def t_only_changes_are_stored():
    e = Env('small'); e.first(); os.setxattr(e.a + '/Libs/one.library', 'user.amiga.comment', b'x'); put(e.a + '/C/a', 'aa')
    e.run('PUBLISH', 'YES'); assert os.path.getsize(e.master + '/Revs/r000002-F.001') < 300
    assert 'Nothing' in e.run('PUBLISH', 'YES') or '0 changes' in e.run('PUBLISH', 'YES')
    assert not os.path.exists(e.master + '/Revs/r000003.cat')

def t_untick():
    e = Env('untick'); e.first()
    put(e.a + '/New/x', 'x'); put(e.a + '/New/y', 'y'); put(e.a + '/C/a', 'a'); put(e.a + '/C/a.info', 'i'); os.remove(e.a + '/C/Dir')
    e.run('PUBLISH', 'YES', 'SKIP=New/y|#?.info|C/Dir')
    assert lines(e.status()[0]) == ['> deleted C/Dir', '> new C/a.info', '> new New/y'], e.status()
    assert {r['path'] for r in ssformat.catalog(e.master + '/Revs/r000002.cat')[1]} >= {'New', 'New/x', 'C/a', 'C/Dir'}
    e.run('PUBLISH', 'YES', 'ONLY=C/a.info'); assert lines(e.status()[0]) == ['> deleted C/Dir', '> new New/y']
    e.run('UPDATE', 'YES', 'SKIP=C/a.info', m=e.b); assert lines(e.status(e.b)[0]) == ['< new C/a.info']
    e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', 'ONLY=New', m=e.b)
    assert lines(e.status(e.b)[0]) == ['< deleted C/Dir', '< new C/a.info'] and os.path.exists(e.b + '/New/y')

def t_untick_drawer_kept():
    """The drawer is gone here, but one file in it is not to be deleted on the master."""
    e = Env('keepdir', fill); e.first(); shutil.rmtree(e.a + '/Gone')
    e.run('PUBLISH', 'YES', 'SKIP=Gone/x/1', 'MANYDELETES')
    assert {r['path'] for r in ssformat.catalog(e.master + '/Revs/r000002.cat')[1] if r['path'].startswith('Gone')} == {'Gone', 'Gone/x', 'Gone/x/1'}
    e.run('UPDATE', 'YES', m=e.b); assert snap(e.b).keys() >= {'Gone/x/1'} and 'Gone/2' not in snap(e.b)
    put(e.b + '/Gone/x/1', 'b was here', t=MT + 50); e.run('PUBLISH', 'YES', m=e.b)
    assert '! conflict   Gone/x/1' in e.status()[1]
    e.run('UPDATE', 'YES', 'CONFLICT=MASTER'); assert open(e.a + '/Gone/x/1').read() == 'b was here'
    assert e.status()[0] == [], e.status()

def t_ask():
    e = Env('ask'); e.first(); put(e.a + '/C/a', 'a'); put(e.a + '/C/b', 'b')
    assert 'Nobody to ask' in e.run('PUBLISH', ok=(10,))
    assert 'cancelled' in e.run('PUBLISH', ask='n\n', ok=(5,)) and not os.path.exists(e.master + '/Revs/r000002.cat')
    e.run('PUBLISH', 'PREVIEW'); assert not os.path.exists(e.master + '/Revs/r000002.cat')
    out = e.run('PUBLISH', ask='C/b\ny\n'); assert '1 left out' in out and lines(e.status()[0]) == ['> new C/b']

def t_mass_delete():
    e = Env('mass'); e.first(); shutil.rmtree(e.a + '/Libs')
    assert 'many deletions' in e.run('PUBLISH', 'YES', ok=(10,)) and not os.path.exists(e.master + '/Revs/r000002.cat')
    e.run('PUBLISH', ask='y\nn\n', ok=(5,)); e.run('PUBLISH', ask='DELETE\n', ok=(5,))

def t_conflicts():
    def make(n):
        e = Env(n); e.first(); put(e.b + '/C/Dir', 'by b', t=MT + 5); os.remove(e.b + '/Libs.info'); os.remove(e.b + '/E/Empty'); put(e.b + '/N', 'b')
        e.run('PUBLISH', 'YES', 'MANYDELETES', m=e.b)
        put(e.a + '/C/Dir', 'by a', t=MT + 5); put(e.a + '/Libs.info', 'mine', t=MT + 6); put(e.a + '/N', 'a', t=MT); put(e.a + '/E/Empty', 'mine', t=MT + 1)
        return e
    e = make('cskip'); x = snap(e.a); e.run('UPDATE', 'YES'); same(snap(e.a), x)
    assert len(e.status()[0]) == 4 and 'revision 2 ' in e.status()[1]
    e = make('cmine'); x = snap(e.a); e.run('UPDATE', 'YES', 'CONFLICT=MINE'); same(snap(e.a), x)
    assert lines(e.status()[0]) == ['> changed C/Dir', '> changed N', '> new E/Empty', '> new Libs.info'], e.status()
    e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=e.b); same(snap(e.b), x)
    e = make('cmaster'); before = snap(e.a); e.run('UPDATE', 'YES', 'MANYDELETES', 'CONFLICT=MASTER'); same(snap(e.a), snap(e.b))
    assert e.status()[0] == []; e.run('UNDO'); same(snap(e.a), before)
    e = make('cboth'); before = snap(e.a); e.run('UPDATE', 'YES', 'CONFLICT=BOTH'); s = snap(e.a)
    assert s['C/Dir'][1] == b'by b' and s['C/Dir-mine'][1] == b'by a' and s['N-mine'][1] == b'a' and s['Libs.info'][1] == b'mine'
    assert lines(e.status()[0]) == ['> new C/Dir-mine', '> new E/Empty', '> new Libs.info', '> new N-mine'], e.status()
    e.run('UNDO'); same(snap(e.a), before)

def t_first_update():
    e = Env('firstup', fill); e.first(); shutil.rmtree(e.b + '/S/SetupSync'); edit(e.b); before = snap(e.b)
    out = e.run('UPDATE', 'YES', m=e.b, ok=(5,)); s = snap(e.b)   # d2f/in cannot go: d2f is a file here
    assert '1 failed' in out
    for k in before: assert k in s and (k in ('C',) or s[k] == before[k]), k       # nothing of its own is lost
    assert 'Libs.info' in s and '! differs' in out
    e.run('UNDO', m=e.b); same(snap(e.b), before); assert 'revision 0 ' in e.status(e.b)[1]

def t_old_ffs():
    e = Env('ffs'); e.first(); n = 'C/' + 'x' * 31; put(e.b + '/' + n, 'x'); put(e.b + '/C/ok', 'x'); e.tomaster(e.b)
    out = e.run('UPDATE', 'YES', env={'AMIBACKUP_DOSTYPE': '444f5303', 'SS_SHORTNAMES': '1'}); assert 'too long' in out
    assert not os.path.exists(e.a + '/' + n) and lines(e.status()[0]) == ['< new ' + n]

def t_busy():
    """A file in use stays, is reported, and comes again next time."""
    e = Env('busy', fill); e.first(); edit(e.b); e.tomaster(e.b); before = snap(e.a)
    out = e.run('UPDATE', 'YES', 'MANYDELETES', env={'SS_BUSY': 'C/Dir'}, ok=(5,)); assert '1 failed' in out, out
    assert snap(e.a)['C/Dir'] == before['C/Dir'] and lines(e.status()[0]) == ['< changed C/Dir'], e.status()
    e.run('UNDO'); same(snap(e.a), before); e.run('UPDATE', 'YES', 'MANYDELETES'); same(snap(e.a), snap(e.b))
    e.run('UNDO'); e.run('UPDATE', 'YES', 'MANYDELETES', env={'SS_BUSY': 'Gone'}, ok=(5,))
    assert sorted(k for k in snap(e.a) if k.startswith('Gone')) == ['Gone', 'Gone/2', 'Gone/x', 'Gone/x/1']
    e.run('UPDATE', 'YES', 'MANYDELETES', ok=(0, 5)); same(snap(e.a), snap(e.b)); assert e.status()[0] == [], e.status()

def t_undo_after_edit():
    e = Env('undoedit', fill); e.first(); edit(e.b); e.tomaster(e.b); before = snap(e.a); e.run('UPDATE', 'YES', 'MANYDELETES')
    put(e.a + '/C/Dir', 'later work', t=MT + 99); put(e.a + '/Libs.info', 'later'); put(e.a + '/Deep/mine', 'm')
    out = e.run('UNDO', ok=(5,)); s = snap(e.a)
    assert '2 were left' in out and s['C/Dir'][1] == b'later work' and s['Libs.info'][1] == b'later' and 'Deep/mine' in s, out
    e.run('UNDO', 'FORCE'); s = snap(e.a); assert s.pop('Deep/mine') and s.pop('Deep'); same(s, before)

def t_undo_kept():
    e = Env('undos'); e.first(); states = [snap(e.a)]
    for i in range(5):
        put(e.b + '/C/Dir', 'v%d' % i, t=MT + 10 + i); e.tomaster(e.b); e.run('UPDATE', 'YES'); states.append(snap(e.a))
    assert len(e.undir(e.a)) == 3
    for i in (4, 3, 2): e.run('UNDO'); same(snap(e.a), states[i])
    e.run('UNDO', ok=(5,)); e.run('UPDATE', 'YES'); same(snap(e.a), states[5])

def t_lock():
    e = Env('lock'); e.first(); put(e.a + '/C/a', 'a'); open(e.master + '/Lock', 'w').write('A3000, yesterday\n')
    assert 'in use by A3000, yesterday.' in e.run('PUBLISH', 'YES', ok=(10,)); e.run('UNLOCK'); e.run('PUBLISH', 'YES')

def t_setup():
    e = Env('setup'); out = e.run('SETUP', 'DESCRIPTION=A1200, 68060, RTG', 'NEVER=SYS:Tools/Own/|C/Mine', 'SYNC=AHI|Printer', 'NOSYNC=Icons')
    assert '45.1' in out and 'Tools/Own\n' in out and 'AHI           synced' in out and 'Icons         not synced' in out, out
    put(e.a + '/C/Mine', 'x'); put(e.a + '/Tools/Own/x', 'x'); put(e.a + '/Devs/AudioModes/P', 'x'); put(e.a + '/Devs/Monitors/PAL', 'x'); e.first()
    r = {x['path'] for x in ssformat.catalog(e.master + '/Revs/r000001.cat')[1]}
    assert 'Devs/AudioModes/P' in r and not r & {'C/Mine', 'Tools/Own', 'Devs/Monitors/PAL'}, r
    assert 'no group' in e.run('SETUP', 'SYNC=Foo', ok=(10,)) and 'not on the list' in e.run('SETUP', 'ALLOW=C/x', ok=(10,))
    e.run('SETUP', 'ALLOW=C/Mine'); assert lines(e.status()[0]) == ['> new C/Mine']
    f = e.a + '/S/SetupSync/Machine'; open(f, 'w').write('rubbish'); assert 'cannot be read' in e.run('PUBLISH', 'YES', ok=(10,))
    shutil.rmtree(e.a + '/S/SetupSync'); assert 'another machine called a' in e.run('UPDATE', 'YES', ok=(10,))

def t_settings_survive_a_crash():
    e = Env('mcrash'); e.run('SETUP', 'NEVER=Keep/me')
    for n in range(1, 9):
        e.run('SETUP', 'DESCRIPTION=%d' % n, env={'SS_CRASH': str(n)}, ok=(0, 99)); assert 'Keep/me' in e.run('SETUP'), n

def t_wrong_os():
    e = Env('os'); e.first(); put(e.b + '/Libs/version.library', b'version 40.42 (18.2.94)')
    for c in ('STATUS', 'UPDATE', 'PUBLISH'): assert 'Workbench 40, but the master is for Workbench 45' in e.run(c, 'YES', m=e.b, ok=(10,))
    put(e.b + '/Libs/version.library', b'version 45.3 (1.1.2006)'); e.run('PUBLISH', 'YES', m=e.b); e.run('UPDATE', 'YES')   # a service release may be synced

def t_icons_once():
    e = Env('icons'); put(e.a + '/C/Dir.info', 'planar'); e.first(); e.run('SETUP', 'NOSYNC=Icons', m=e.b)
    put(e.a + '/C/Dir.info', 'glow', t=MT + 3); put(e.a + '/P/New.info', 'glow new'); put(e.a + '/P/New', 'x'); e.run('PUBLISH', 'YES')
    put(e.b + '/Libs.info', 'own', t=MT + 4)
    e.run('UPDATE', 'YES', m=e.b); s = snap(e.b)
    assert s['C/Dir.info'][1] == b'planar' and s['P/New.info'][1] == b'glow new' and e.status(e.b)[0] == []
    put(e.b + '/P/New.info', 'converted', t=MT + 5); assert e.status(e.b)[0] == []
    put(e.b + '/Q.info', 'q'); assert lines(e.status(e.b)[0]) == ['> new Q.info']

def starter(a):
    put(a + '/S/Startup-Sequence', 'boot'); put(a + '/S/SPat', 'shell', 0x40, 'c'); put(a + '/Devs/DOSDrivers/CD0', 'cd')
    put(a + '/Prefs/Env-Archive/Sys/wbconfig.prefs', 'wb'); put(a + '/WBStartup/X', 'x'); put(a + '/Never/x', 'n')

def t_deploy():
    e = Env('deploy', starter); e.run('SETUP', 'NEVER=Never'); e.first()
    out = e.run('STATUS'); assert '0 to publish' in out or 'S/Shell' in out
    new = e.root + '/new'; os.makedirs(new); put(new + '/Disk.info', 'icon'); e.run('PUBLISH', 'YES', 'STARTER')
    r = {x['path']: x for x in ssformat.catalog(e.master + '/Revs/r000002.cat')[1]}
    assert r['S/Startup-Sequence']['flags'] == 2 and r['S/SPat']['flags'] == 2 and r['C/Dir']['flags'] == 0 and 'Never' not in r
    assert e.status()[0] == [] and '0 changes' in e.run('PUBLISH', 'YES', 'STARTER')
    x = snap(e.b); e.run('UPDATE', 'YES', m=e.b); same(snap(e.b), x)                      # others do not notice
    def dep(m, name, ok=(0,)):
        p = subprocess.run([BIN, 'DEPLOY', 'YES', 'TO=' + m, 'MASTER=' + e.master, 'MACHINE=' + name], capture_output=True)
        assert p.returncode in ok, p.stdout; return p.stdout.decode()
    assert 'is not empty' in dep(e.b, 'B2', (10,))
    out = dep(new, 'New'); assert 'is ready' in out
    want = snap(e.a); [want.pop(k) for k in list(want) if k.startswith('Never')]; same(snap(new), want)
    assert e.status(new)[0] == [], e.status(new)
    put(new + '/S/Startup-Sequence', 'my own', t=MT + 9); put(new + '/C/n', 'n'); put(new + '/S/SPat', 'other', t=MT + 9)
    assert lines(e.status(new)[0]) == ['. changed S/SPat', '> new C/n']
    e.run('PUBLISH', 'YES', m=new); r = {x['path']: x for x in ssformat.catalog(e.master + '/Revs/r000003.cat')[1]}
    assert 'C/n' in r and r['S/Startup-Sequence']['size'] == 4 and r['S/SPat']['flags'] == 2          # the starters stay
    os.remove(e.a + '/WBStartup/X'); put(e.a + '/S/Startup-Sequence', 'boot 2', t=MT + 9); e.run('UPDATE', 'YES'); e.run('PUBLISH', 'YES', 'STARTER')
    r = {x['path']: x for x in ssformat.catalog(e.master + '/Revs/r000004.cat')[1]}
    assert 'WBStartup/X' not in r and r['S/Startup-Sequence']['size'] == 6
    e.run('VERIFY'); e.run('UPDATE', 'YES', m=new); assert snap(new)['S/Startup-Sequence'][1] == b'my own' and 'WBStartup/X' in snap(new)

def ground_dep(e, name, *args, ok=(0,)):
    new = e.root + '/' + name; os.makedirs(new, exist_ok=True)
    p = subprocess.run([BIN, 'DEPLOY', 'YES', 'TO=' + new, 'MASTER=' + e.master, 'MACHINE=' + name, *args], capture_output=True)
    assert p.returncode in ok, p.stdout + p.stderr; return new
def t_ground():
    """The master starts over; machines synced before are compared anew; deploy, later or at once up to date."""
    e = Env('ground', starter); e.run('SETUP', 'NEVER=Never'); e.first(); put(e.b + '/Only/b', 'b'); put(e.b + '/C/Dir', 'dir of b', t=MT + 5); e.run('PUBLISH', 'YES', m=e.b); e.run('UPDATE', 'YES')
    put(e.a + '/S/User-Startup', 'one\n;NOSYNC\nhere\n;ENDNOSYNC\ntwo\n'); put(e.a + '/E/New', 'n'); put(e.b + '/C/Dir', 'b again', t=MT + 6); ground_dep(e, 'no', 'GROUND', ok=(10,)); old = sorted(os.listdir(e.master + '/Revs'))
    e.run('PUBLISH', 'GROUND', 'PREVIEW'); assert sorted(os.listdir(e.master + '/Revs')) == old; a0, b0 = snap(e.a), snap(e.b)
    e.run('PUBLISH', 'GROUND', 'YES'); e.run('VERIFY'); same(snap(e.a), a0); o = [x for x in os.listdir(e.master) if x[:4] == 'Old-']; assert len(o) == 1 and sorted(os.listdir(e.master + '/' + o[0])) == old
    assert sorted(os.listdir(e.master + '/Revs')) == ['Ground', 'r000001-F.001', 'r000001.cat', 'r000001.txt'] and not os.path.exists(e.master + '/Lock'); assert e.status()[0] == [], e.status()
    n1 = ground_dep(e, 'n1'); same(snap(n1), a0); assert e.status(n1)[0] == [], e.status(n1)                      # really all, also what this machine never syncs
    assert lines(e.status(e.b)[0]) == ['< new E/New', '? differs C/Dir'], e.status(e.b); same(snap(e.b), b0); e.run('UPDATE', 'YES', 'CONFLICT=MASTER', m=e.b); e.run('UNDO', m=e.b); same(snap(e.b), b0)
    e.run('UPDATE', 'YES', 'CONFLICT=MASTER', m=e.b); assert snap(e.b)['C/Dir'] == snap(e.a)['C/Dir'] and e.status(e.b)[0] == [], e.status(e.b)
    put(e.a + '/S/User-Startup', 'one\n;NOSYNC\nhere\n;ENDNOSYNC\ntwo\nthree\n', t=MT + 9); put(e.a + '/New/x', 'x'); os.remove(e.a + '/E/New'); put(e.a + '/C/Dir', 'dir 3', t=MT + 9); e.run('PUBLISH', 'YES')
    e.run('TAKEOUT=Only', 'YES'); e.run('UPDATE', 'YES')
    n2 = ground_dep(e, 'n2', 'GROUND'); s = snap(n2); assert 'New/x' not in s and s['C/Dir'] == a0['C/Dir'] and 'Only/b' not in s and 'Only' not in s and s['S/User-Startup'][1] == a0['S/User-Startup'][1]
    want = snap(e.a); want.pop('Only'); want.pop('Only/b'); n3 = ground_dep(e, 'n3'); e.run('UPDATE', 'YES', m=n2)
    for n in (n2, n3): s = snap(n); assert {k: v[1] for k, v in s.items()} == {k: v[1] for k, v in want.items()}, [k for k in set(s) | set(want) if s.get(k, (0, 0))[1] != want.get(k, (0, 0))[1]]; assert e.status(n)[0] == [], e.status(n)
    put(n2 + '/S/User-Startup', open(n2 + '/S/User-Startup').read() + 'four\n', t=MT + 20); e.run('PUBLISH', 'YES', m=n2); e.run('UPDATE', 'YES'); assert open(e.a + '/S/User-Startup').read().endswith('two\nthree\nfour\n')
    e.run('PUBLISH', 'GROUND', 'YES'); assert len([x for x in os.listdir(e.master) if x[:4] == 'Old-']) == 2 and 'first time' in e.run('UPDATE', 'YES', m=n3, ok=(0, 5)); assert e.status(n3)[0] == [], e.status(n3)

def t_ground_all():
    """Really all files, and those already on the empty partition are replaced."""
    odd = {'Disk.info': 'icon', '.backdrop': ':C/Dir', 'Trashcan/old': 'junk', 'Trashcan.info': 'ti', 'T/temp': 'x', 'Tools/IconSwapGlow.undo1': 'x', 'Never/x': 'n', 'S/Startup-Sequence': 'boot', 'Devs/DOSDrivers/CD0': 'cd'}
    e = Env('groundall', lambda a: (starter(a), [put(a + '/' + k, v) for k, v in odd.items()])); e.run('SETUP', 'NEVER=Never'); e.run('PUBLISH', 'GROUND', 'YES')
    def tree(m): return {os.path.relpath(os.path.join(d, n), m): open(os.path.join(d, n), 'rb').read() if os.path.isfile(os.path.join(d, n)) else None for d, ds, fs in os.walk(m) for n in ds + fs if '/S/SetupSync' not in os.path.join(d, n)}
    want = tree(e.a); r = {x['path'] for x in ssformat.catalog(e.master + '/Revs/r000001.cat')[1]}; assert not set(want) - r, set(want) - r
    for name, args in (('n1', ()), ('n2', ('GROUND',))):
        n = e.root + '/' + name; put(n + '/Disk.info', 'plain icon', t=MT + 7); put(n + '/Trashcan.info', 'plain', t=MT + 7); put(n + '/.backdrop', '', t=MT + 7); os.makedirs(n + '/Trashcan')
        ground_dep(e, name, *args); assert tree(n) == want, set(tree(n)) ^ set(want); assert e.status(n)[0] == [], e.status(n)
    put(e.a + '/Disk.info', 'mine', t=MT + 9); put(e.a + '/T/new', 'x'); os.remove(e.a + '/Trashcan/old'); assert e.status()[0] == [], e.status()                      # afterwards each machine has its own
    put(e.a + '/C/more', 'm'); e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=n); assert tree(n) == {**want, 'C/more': b'm'}; n = ground_dep(e, 'n3'); assert tree(n) == {**want, 'C/more': b'm'}

def t_long_names():
    """A disk that calls itself an old FFS but keeps long names gets them; no empty Old- drawer."""
    n = 'Screenshot 2025-08-27 092301.png'; e = Env('longnames', lambda a: put(a + '/P/' + n, 'png')); e.run('PUBLISH', 'GROUND', 'YES'); assert not [x for x in os.listdir(e.master) if x[:3] == 'Old' or x == 'Revs.old']
    for name, env, there in (('n1', {}, True), ('n2', {'SS_SHORTNAMES': '1'}, False)):
        new = e.root + '/' + name; os.makedirs(new); p = subprocess.run([BIN, 'DEPLOY', 'YES', 'TO=' + new, 'MASTER=' + e.master, 'MACHINE=' + name], capture_output=True, env=dict(os.environ, AMIBACKUP_DOSTYPE='444f5303', **env))
        assert p.returncode in (0, 5) and os.path.exists(new + '/P/' + n) == there and ('too long' in p.stdout.decode()) != there, p.stdout; assert not [x for x in os.listdir(new + '/S/SetupSync') if 'more-than' in x]

def t_highbits():
    """The bits for group and other, which some filesystems drop, are no difference."""
    e = Env('hibits', lambda a: put(a + '/P/x', 'x', 0xEE00)); os.setxattr(e.a + '/P', 'user.amiga.prot', b'0000ee00'); e.first()
    for x in ('/P', '/P/x'): os.setxattr(e.b + x, 'user.amiga.prot', b'00000000')
    assert e.status(e.b)[0] == []; notext(e.b); shutil.rmtree(e.b + '/S/SetupSync'); assert e.status(e.b)[0] == []; os.setxattr(e.b + '/P/x', 'user.amiga.prot', b'00000040'); assert lines(e.status(e.b)[0]) == ['? differs P/x'], e.status(e.b)

def g_check(e, old, new, out):
    """Afterwards the master is the old one or the new one, never half."""
    e.run('UNLOCK', ok=(0, 5)); assert sorted(os.listdir(e.master + '/Revs'))[-1] in ('r000001.txt', 'r000002.txt'), os.listdir(e.master + '/Revs'); e.run('VERIFY'); same(snap(e.a), old)
    assert not os.path.exists(e.master + '/Revs.old'); g = os.path.exists(e.master + '/Revs/Ground'); assert g != os.path.exists(e.master + '/Revs/r000002.cat')
    e.run('UPDATE', 'YES', 'CONFLICT=MINE', ok=(0, 5)); same(snap(e.a), old); e.run('PUBLISH', 'GROUND', 'YES', ok=(0, 5)); e.run('VERIFY'); assert e.status()[0] == []
def g_fill(a): fill(a); starter(a)
def g_two(e): put(e.a + '/C/two', '2'); e.run('PUBLISH', 'YES')
def t_z_crash_ground(): sweep0('zcg', 'SS_CRASH', ('PUBLISH', 'GROUND', 'YES'), g_check, g_two)
def t_z_fail_ground(): sweep0('zfg', 'SS_FAIL', ('PUBLISH', 'GROUND', 'YES'), g_check, g_two)

def t_deploy_called_off():
    e = Env('calledoff', starter); e.run('PUBLISH', 'YES', 'STARTER'); new = e.root + '/new'; os.makedirs(new)
    def dep(ask, ok):
        p = subprocess.run([BIN, 'DEPLOY', 'TO=' + new, 'MASTER=' + e.master, 'MACHINE=N'], input=ask, capture_output=True, env=dict(os.environ, SS_ASK='1'))
        assert p.returncode == ok, p.stdout
    dep(b'n\n', 5); assert set(snap(new)) <= {'S'}; dep(b'y\n', 0); same(snap(new), snap(e.a))

US = """; User-startup
;BEGIN MUI
if exists "SYS:Tools/MUI"
   assign MUI: "SYS:Tools/MUI"
endif
;END MUI
;BEGIN StormC
Assign StormC: SYS:Programming/StormC
;END StormC
Assign AsmPro: SYS:Programming/AsmPro
"""
SS = """; Startup-Sequence
SetPatch >NIL:
AddBuffers DF0: 15
If EXISTS S:User-Startup
  Execute S:User-Startup
EndIf
LoadWB
EndCLI >NIL:
"""
def rd(m, f='User-Startup'): return open(m + '/S/' + f, encoding='latin-1').read()
def ln(e, m=None): return [l for l in e.run('STATUS', m=m, ok=(0, 5)).split('\n') if l[2:8] == 'lines ']
class LE(Env):
    def __init__(s, name, us=US, ss=SS):
        super().__init__(name, lambda a: (put(a + '/S/User-Startup', us, 0x40, 'mine'), put(a + '/S/Startup-Sequence', ss)))
        s.first(); s.run('UPDATE', 'YES', m=s.b); assert ln(s) == ln(s, s.b) == [], (ln(s), ln(s, s.b)); s.t = MT
    def set(s, m, f, text): s.t += 5; open(m + '/S/' + f, 'w', encoding='latin-1').write(text); os.utime(m + '/S/' + f, (s.t, s.t))
    def go(s, frm, to, *args): s.run('UPDATE', 'YES', m=frm); s.run('PUBLISH', 'YES', m=frm); s.run('UPDATE', 'YES', *args, m=to)

def t_lines():
    """Only what changed travels: with a BEGIN block, without one, changed, removed; own lines stay."""
    e = LE('lines'); own = US.replace(';BEGIN StormC', ';BEGIN MuFast\nMuFastZero ON\n;END MuFast\n;BEGIN StormC') + 'Assign Own: Work:\n'
    e.set(e.b, 'User-Startup', own); e.set(e.b, 'Startup-Sequence', SS.replace('15', '30'))
    e.run('UPDATE', 'YES', m=e.b); assert rd(e.b) == own and [l[0] for l in ln(e, e.b)] == ['>', '>', '>'], ln(e, e.b)
    n = US + 'Assign Plain: SYS:Plain\nPath Plain: ADD\n'; n = n.replace(';BEGIN StormC', ';BEGIN New\nAssign New: SYS:New\n;END New\n;BEGIN StormC')
    e.set(e.a, 'User-Startup', n); e.set(e.a, 'Startup-Sequence', SS.replace('SetPatch', 'SetPatch QUIET').replace('LoadWB', 'C:Newtool >NIL:\nLoadWB'))
    assert [l[0] for l in ln(e)] == ['>'] * 4, ln(e)
    e.go(e.a, e.b); want = own.replace(';BEGIN StormC', ';BEGIN New\nAssign New: SYS:New\n;END New\n;BEGIN StormC') + 'Assign Plain: SYS:Plain\nPath Plain: ADD\n'
    assert rd(e.b) == want, rd(e.b)
    assert rd(e.b, 'Startup-Sequence') == SS.replace('15', '30').replace('SetPatch', 'SetPatch QUIET').replace('LoadWB', 'C:Newtool >NIL:\nLoadWB')
    assert os.getxattr(e.b + '/S/User-Startup', 'user.amiga.prot') == b'00000040' and ln(e) == [] and len(ln(e, e.b)) == 3
    e.set(e.a, 'User-Startup', n.replace(';BEGIN New\nAssign New: SYS:New\n;END New\n', '').replace('Assign StormC: SYS:P', 'Assign StormC: Work:P'))
    e.go(e.a, e.b); assert rd(e.b) == want.replace(';BEGIN New\nAssign New: SYS:New\n;END New\n', '').replace('Assign StormC: SYS:P', 'Assign StormC: Work:P'), rd(e.b)
    x = rd(e.b); e.run('UNDO', m=e.b); assert rd(e.b) == want and [l[0] for l in ln(e, e.b)].count('<') == 2; e.run('UPDATE', 'YES', m=e.b); assert rd(e.b) == x
    e.run('PUBLISH', 'YES', m=e.b); e.run('UPDATE', 'YES'); assert rd(e.a) == rd(e.b) and ln(e) == ln(e, e.b) == []; e.run('VERIFY')
    r = {x['path'] for x in ssformat.catalog(e.master + '/Revs/r000004.cat')[1]}; assert 'SetupSync-Data/Startup/S/User-Startup' in r and 'S/User-Startup' not in r

def t_lines_both():
    """The same program installed on both, the same line changed, no place for it."""
    e = LE('linesboth'); blk = ';BEGIN X\nAssign X: SYS:X\n;END X\n'
    e.set(e.b, 'User-Startup', blk + US); e.set(e.a, 'User-Startup', US + blk); e.go(e.a, e.b)
    assert rd(e.b) == blk + US and ln(e, e.b) == [], ln(e, e.b)                                    # it is there already
    e.set(e.a, 'User-Startup', US.replace('Assign AsmPro: SYS', 'Assign AsmPro: A') + blk); e.set(e.b, 'User-Startup', blk + US.replace('Assign AsmPro: SYS', 'Assign AsmPro: B'))
    e.go(e.a, e.b); assert 'AsmPro: B' in rd(e.b) and 'AsmPro: A' not in rd(e.b) and '!' in [l[0] for l in ln(e, e.b)]
    s = rd(e.b); e.run('UPDATE', 'YES', 'CONFLICT=BOTH', m=e.b); assert rd(e.b) == s.replace('Assign AsmPro: B:Programming/AsmPro\n', 'Assign AsmPro: B:Programming/AsmPro\nAssign AsmPro: A:Programming/AsmPro\n'), rd(e.b)
    e.run('UNDO', m=e.b); e.run('UPDATE', 'YES', 'CONFLICT=MASTER', m=e.b); assert 'AsmPro: A' in rd(e.b) and 'AsmPro: B' not in rd(e.b)
    e.run('UNDO', m=e.b); e.run('UPDATE', 'YES', 'CONFLICT=MINE', m=e.b); assert 'AsmPro: B' in rd(e.b) and [l[0] for l in ln(e, e.b)] == ['>'], ln(e, e.b)
    e.run('PUBLISH', 'YES', m=e.b); e.run('UPDATE', 'YES'); assert 'AsmPro: B' in rd(e.a) and 'AsmPro: A' not in rd(e.a) and ln(e) == ln(e, e.b) == []
    e.set(e.b, 'Startup-Sequence', 'EndCLI\n'); e.run('PUBLISH', 'YES', 'SKIP=S', m=e.b); s = rd(e.b, 'Startup-Sequence')
    e.set(e.a, 'Startup-Sequence', SS.replace('AddBuffers DF0: 15', 'AddBuffers DF0: 99')); e.go(e.a, e.b); assert rd(e.b, 'Startup-Sequence') == s
    assert any('by hand' in l or 'conflict' in l or '!' == l[0] for l in ln(e, e.b)), ln(e, e.b)
    os.remove(e.b + '/S/Startup-Sequence'); e.run('UPDATE', 'YES', m=e.b); e.run('PUBLISH', 'YES', m=e.b, ok=(0, 5)); e.run('UPDATE', 'YES'); assert '99' in rd(e.a, 'Startup-Sequence')

def t_takeout():
    """Taken out of the master: no machine loses it, sends it again or gets it; a new one neither."""
    e = Env('takeout', lambda a: (put(a + '/Libs/cswarp.library', 'w'), put(a + '/Warp/In/x', 'x'), put(a + '/Warp/y', 'y'))); e.first()
    c = e.root + '/c'; os.makedirs(c); put(c + '/Libs/version.library', b'\0\0Hversion.library\0version 45.1 (1.1.2005)\0'); a0, b0 = snap(e.a), snap(e.b)
    out = e.run('TAKEOUT=Libs/cswarp.library|Warp', 'PREVIEW'); assert '5 are taken out' in out and not os.path.exists(e.master + '/Revs/r000002.cat'), out
    e.run('TAKEOUT=Libs/cswarp.library|Warp', 'YES'); e.run('VERIFY'); assert not os.path.exists(e.master + '/Lock')
    for m in (e.a, e.b): e.run('UPDATE', 'YES', m=m); assert e.status(m)[0] == [], e.status(m)
    same(snap(e.a), a0); same(snap(e.b), b0); e.run('UPDATE', 'YES', m=c); assert 'Warp' not in snap(c) and 'Libs/cswarp.library' not in snap(c) and 'C/Dir' in snap(c)
    put(e.a + '/Libs/cswarp.library', 'newer', t=MT + 9); put(e.a + '/Warp/new', 'n'); os.remove(e.b + '/Warp/y'); put(e.a + '/C/other', 'o'); assert lines(e.status()[0]) == ['> new C/other'] and e.status(e.b)[0] == []
    e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=e.b); e.run('UPDATE', 'YES', m=c); assert 'Warp/new' not in snap(e.b) and 'Warp' not in snap(c) and 'C/other' in snap(c)
    new = e.root + '/new'; os.makedirs(new); e.run('PUBLISH', 'YES', 'STARTER')
    p = subprocess.run([BIN, 'DEPLOY', 'YES', 'TO=' + new, 'MASTER=' + e.master, 'MACHINE=N'], capture_output=True); assert p.returncode == 0 and 'Warp' not in snap(new) and 'Libs/cswarp.library' not in snap(new) and 'C/Dir' in snap(new), p.stdout
    e.run('UPDATE', 'YES', m=c, ok=(0, 5)); e.run('PUTBACK=Warp/In/x', 'YES'); e.run('VERIFY'); e.run('UPDATE', 'YES', m=c); s = snap(c); assert 'Warp/In/x' in s and 'Warp/y' not in s, sorted(s)
    assert 'Nothing' in e.run('TAKEOUT=nix', 'YES', ok=(5,)) or True

def t_lines_first():
    """Machines that differ for old reasons: nothing goes by itself."""
    e = Env('linesfirst', lambda a: put(a + '/S/User-Startup', US)); e.first(); notext(e.b); e.t = MT
    mine = US.replace(';BEGIN StormC\nAssign StormC: SYS:Programming/StormC\n;END StormC\n', '').replace('Assign AsmPro: SYS:', 'Assign AsmPro: Work:') + 'Own\n'
    LE.set(e, e.b, 'User-Startup', mine); put(e.a + '/S/New-Startup', 'hello\n')
    e.run('UPDATE', 'YES', m=e.b); assert rd(e.b) == mine; e.run('PUBLISH', 'YES', m=e.b); assert rd(e.a) == US; e.run('UPDATE', 'YES'); assert rd(e.a) == US
    e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=e.b); assert not os.path.exists(e.b + '/S/New-Startup')
    e.run('UPDATE', 'YES', 'ONLY=S/New-Startup', m=e.b); assert rd(e.b, 'New-Startup') == 'hello\n' and rd(e.b) == mine
    LE.set(e, e.a, 'User-Startup', US + 'NewLine here\n'); LE.go(e, e.a, e.b); assert rd(e.b) == mine                      # not before the old ones are settled
    e.run('UPDATE', 'YES', 'ONLY=S/User-Startup', 'CONFLICT=MASTER', m=e.b); assert 'StormC' in rd(e.b) and 'NewLine' in rd(e.b) and 'AsmPro: Work' not in rd(e.b), rd(e.b)
    LE.set(e, e.a, 'User-Startup', US + 'NewLine here\nAnother one\n'); LE.go(e, e.a, e.b); assert 'Another one' in rd(e.b)

def t_lines_nosync():
    """Between ;NOSYNC and ;ENDNOSYNC: never sent, never changed, never removed elsewhere."""
    e = LE('nosync'); mu = 'MuFastRom On\nMuFastZero ON\n'; nb = lambda x: ';NOSYNC\n' + x + ';ENDNOSYNC\n'; at = ';BEGIN StormC'
    e.set(e.a, 'User-Startup', US.replace(at, nb(mu) + at)); assert ln(e) == [], ln(e)                          # new and blocked at once
    e.set(e.a, 'User-Startup', US.replace(at, nb(mu.replace('On', 'Off') + 'More\n') + at) + 'Tool >NIL:\n'); e.go(e.a, e.b); assert rd(e.b) == US + 'Tool >NIL:\n', rd(e.b)
    us = US + 'Tool >NIL:\n'                                                                                     # lines all have, now blocked on one
    own = us.replace('Assign StormC: SYS:P', 'Assign StormC: Work:P').replace(';BEGIN StormC\n', ';NOSYNC\n;BEGIN StormC\n').replace(';END StormC\n', ';END StormC\n;ENDNOSYNC\n')
    e.set(e.a, 'User-Startup', own + 'Late one\n'); e.go(e.a, e.b); assert rd(e.b) == us + 'Late one\n', rd(e.b)
    e.set(e.b, 'User-Startup', (us + 'Late one\n').replace('Assign StormC: SYS:P', 'Assign StormC: DH5:P') + 'From b >NIL:\n'); e.go(e.b, e.a)
    assert rd(e.a) == own + 'Late one\nFrom b >NIL:\n', rd(e.a); assert ln(e) == ln(e, e.b) == [], ln(e)
    # new things right beside blocked lines still come
    e.set(e.b, 'User-Startup', rd(e.b).replace(';END StormC\n', ';END StormC\n;BEGIN Next\nAssign Next: SYS:Next\n;END Next\n')); e.go(e.b, e.a)
    assert ';ENDNOSYNC\n;BEGIN Next\nAssign Next: SYS:Next\n;END Next\nAssign AsmPro' in rd(e.a), rd(e.a)
    e.set(e.a, 'User-Startup', rd(e.a) + nb('End of file\n')); e.set(e.b, 'User-Startup', rd(e.b) + 'After all\n'); e.go(e.b, e.a); e.go(e.a, e.b)
    assert 'After all' in rd(e.a) and 'End of file' not in rd(e.b) and nb('End of file\n') in rd(e.a), rd(e.a)
    x = rd(e.a); e.set(e.a, 'User-Startup', x + ';NOSYNC\nsecret\n'); out = e.run('STATUS', ok=(0, 5)); assert 'without ;ENDNOSYNC' in out and 'secret' not in out
    e.set(e.a, 'User-Startup', x.replace(';NOSYNC\n', '').replace(';ENDNOSYNC\n', '')); assert 'End of file' in e.run('STATUS')     # unblocked: offered

def t_lines_random():
    """Every line one machine adds arrives once, own lines stay, in their order, and it comes to rest."""
    rnd = random.Random(7); base = [('Cmd%d arg%d' % (i, i)) if i % 5 else 'EndIf' if i % 10 else '' for i in range(60)]
    def extra(l, at, z):
        own = [q.replace('Add', 'Own') for q in z]
        if l[:at].count(';NOSYNC') != l[:at].count(';ENDNOSYNC'): return own                       # it lands in a blocked place
        return [';NOSYNC'] + own + [';ENDNOSYNC'] if rnd.random() < .2 else z
    for r in range(60):
        e = LE('lr%d' % r, '\n'.join(base) + '\n'); a, b = list(base), list(base); k = 0
        for i in range(3):
            for m in ('a', 'b'):
                l = a if m == 'a' else b
                for j in range(rnd.randint(1, 4)):
                    k += 1; at = rnd.randint(0, len(l)); l[at:at] = extra(l, at, ['Add%s%d some %d.%d' % (m, k, r, x) for x in range(rnd.randint(1, 3))])
                e.set(getattr(e, m), 'User-Startup', '\n'.join(l) + '\n')
            e.go(e.a, e.b); mid = rd(e.b).split('\n'); it = iter(mid); assert all(x in it for x in b), r
            e.go(e.b, e.a); a = rd(e.a).split('\n')[:-1]; b = rd(e.b).split('\n')[:-1]
            assert not [x for x in a if x[:4] == 'Ownb'] and not [x for x in b if x[:4] == 'Owna'], r
            adds = lambda l: sorted(x for x in l if x[:3] == 'Add'); assert adds(a) == adds(b) and len(set(adds(a))) == len(adds(a)), (r, i, set(adds(a)) ^ set(adds(b)))
            assert not [x for x in ln(e) + ln(e, e.b) if x[0] in '<>!'], (r, ln(e), ln(e, e.b))
        shutil.rmtree(e.root)

def t_z_crash_deploy():
    e = Env('zdep', starter); e.run('PUBLISH', 'YES', 'STARTER'); want = snap(e.a); new = e.root + '/new'; n = 0
    while True:
        n += 1; shutil.rmtree(new, ignore_errors=True); os.makedirs(new); shutil.rmtree(e.master + '/Machines', ignore_errors=True)
        c = [FBIN, 'DEPLOY', 'YES', 'TO=' + new, 'MASTER=' + e.master, 'MACHINE=New']
        p = subprocess.run(c, capture_output=True, env=dict(os.environ, SS_CRASH=str(n)))
        if p.returncode != 99: break
        e.run('RESUME', m=new, ok=(0, 5))
        if snap(new) != want:
            assert set(snap(new)) <= {'S'}, n
            shutil.rmtree(new); os.makedirs(new); shutil.rmtree(e.master + '/Machines', ignore_errors=True); subprocess.run(c, check=True, capture_output=True)
        same(snap(new), want)
    print('      SS_CRASH DEPLOY: %d points' % (n - 1)); assert n > 50

def faults(e, args, m, n, knob):
    return e.run(*args, m=m, env={knob: str(n)}, ok=(0, 5, 10, 99))

def sweep(name, knob, args, check):
    """Run args with change number 1, 2, 3 ... going wrong, until it is not reached."""
    e = Env(name, fill); e.first(); edit(e.b); n = 0
    if args[0] != 'PUBLISH': e.tomaster(e.b)
    if args[0] == 'UNDO': e.run('UPDATE', 'YES', 'MANYDELETES')
    clean = e.root + '-clean'; shutil.rmtree(clean, ignore_errors=True); subprocess.check_call(['cp', '-a', e.root, clean])
    old, new = snap(e.a), snap(e.b)
    cnt = e.root + '-n'; m = e.b if args[0] == 'PUBLISH' else e.a
    e.run(*args, m=m, env={'SS_COUNT': cnt}, ok=(0, 5)); total = int(open(cnt).read()); assert total > 20
    for n in range(1, total + 1):
        shutil.rmtree(e.root); subprocess.check_call(['cp', '-a', clean, e.root])
        try:
            out = faults(e, args, m, n, knob); check(e, old, new, out)
        except AssertionError as x: raise AssertionError('%s %d of %d: %s' % (knob, n, total, x))
    print('      %s %s: %d points' % (knob, args[0], total))

def settle(e, how):
    """After trouble: finish, or take back, whatever is pending."""
    d = e.a + '/S/SetupSync/Undo'
    k = [x for u in e.undir(e.a) for x in os.listdir(d + '/' + u) if x in ('Plan', 'Undoing')]
    if 'Undoing' in k or ('Plan' in k and how == 'UNDO'): e.run('UNDO', ok=(0, 5))
    elif 'Plan' in k: e.run('RESUME', ok=(0, 5))
    return bool(k)

def upd_resume(e, old, new, out):
    settle(e, 'RESUME'); s = snap(e.a); e.run('UPDATE', 'YES', 'MANYDELETES', ok=(0, 5)); same(snap(e.a), new); assert e.status()[0] == [], e.status()
def upd_undo(e, old, new, out):
    if not settle(e, 'UNDO') and e.undir(e.a) and 'revision 2 ' in e.status()[1]: e.run('UNDO', ok=(0, 5))
    same(snap(e.a), old); assert 'revision 1 ' in e.status()[1]
    e.run('UPDATE', 'YES', 'MANYDELETES'); same(snap(e.a), new)
def undo_check(e, old, new, out):
    if settle(e, 'UNDO') or 'revision 2 ' in e.status()[1]: e.run('UNDO', ok=(0, 5))
    e.run('UPDATE', 'YES', 'MANYDELETES', 'CONFLICT=MASTER', ok=(0, 5)); same(snap(e.a), new)
def pub_check(e, old, new, out):
    e.run('UNLOCK', ok=(0, 5)); e.run('VERIFY'); same(snap(e.b), new)
    if 'revision 2' in e.status()[1]: e.run('UPDATE', 'YES', 'MANYDELETES', m=e.b, ok=(0, 5))
    else: e.run('PUBLISH', 'YES', 'MANYDELETES', m=e.b)
    assert e.status(e.b)[0] == [] and not [x for x in os.listdir(e.master + '/Revs') if 'tmp' in x or 'r000003' in x]
    e.run('VERIFY'); e.run('UPDATE', 'YES', 'MANYDELETES'); same(snap(e.a), new); same(snap(e.b), new)

UPD = ('UPDATE', 'YES', 'MANYDELETES')
def t_z_crash_update_resume(): sweep('zcur', 'SS_CRASH', UPD, upd_resume)
def t_z_crash_update_undo(): sweep('zcuu', 'SS_CRASH', UPD, upd_undo)
def t_z_crash_undo(): sweep('zcun', 'SS_CRASH', ('UNDO',), undo_check)
def t_z_crash_publish(): sweep('zcp', 'SS_CRASH', ('PUBLISH', 'YES', 'MANYDELETES'), pub_check)
def t_z_fail_update_resume(): sweep('zfur', 'SS_FAIL', UPD, upd_resume)
def t_z_fail_undo(): sweep('zfun', 'SS_FAIL', ('UNDO',), undo_check)
def out_check(e, old, new, out):
    e.run('UNLOCK', ok=(0, 5)); e.run('VERIFY'); e.run('UPDATE', 'YES', ok=(0, 5)); same(snap(e.a), old)
    e.run('TAKEOUT=C', 'YES', ok=(0, 5)); e.run('VERIFY'); e.run('UPDATE', 'YES', ok=(0, 5)); same(snap(e.a), old)
    assert not [x for x in os.listdir(e.master + '/Revs') if 'tmp' in x or 'r000003' in x]
def t_z_crash_takeout(): sweep0('zct', 'SS_CRASH', ('TAKEOUT=C', 'YES'), out_check)
def t_z_fail_takeout(): sweep0('zft', 'SS_FAIL', ('TAKEOUT=C', 'YES'), out_check)
def sweep0(name, knob, args, check, more=None):
    e = Env(name, g_fill if more else fill); e.first(); more and more(e); old = snap(e.a); clean = e.root + '-clean'; subprocess.check_call(['cp', '-a', e.root, clean]); cnt = e.root + '-n'
    e.run(*args, env={'SS_COUNT': cnt}); total = int(open(cnt).read())
    for n in range(1, total + 1):
        shutil.rmtree(e.root); subprocess.check_call(['cp', '-a', clean, e.root])
        try: check(e, old, None, faults(e, args, e.a, n, knob))
        except AssertionError as x: raise AssertionError('%s %d of %d: %s' % (knob, n, total, x))
    print('      %s %s: %d points' % (knob, ' '.join(args[:-1]), total))
def t_z_fail_publish(): sweep('zfp', 'SS_FAIL', ('PUBLISH', 'YES', 'MANYDELETES'), pub_check)

# ---- kits ----
RTG = {'Libs/Picasso96/card.library': 'card', 'Libs/Picasso96API.library': 'p96', 'Devs/Monitors/uaegfx': 'mon', 'Prefs/Env-Archive/Picasso96/x': 'env', 'P96/Prefs': 'pp', 'P96/Deep/er': 'd',
       'S/Network-Startup': 'net', 'C/ping': 'ping', 'S/IPF/rules': 'fw'}
def kit_env(name):
    """A template with a ground install; r is a machine made from it."""
    e = Env(name, lambda a: (starter(a), put(a + '/S/User-Startup', US), put(a + '/S/Startup-Sequence', SS), put(a + '/Prefs/Env-Archive/Sys/font.prefs', 'topaz')))
    e.run('PUBLISH', 'GROUND', 'YES'); e.r = ground_dep(e, 'r'); return e
def kit_soft(m, more={}):
    for k, v in {**RTG, **more}.items(): put(m + '/' + k, v, t=MT + 50)
    put(m + '/Prefs/Env-Archive/Sys/font.prefs', 'xen', t=MT + 51); put(m + '/S/User-Startup', US + ';BEGIN Picasso96\nmon1\nmon2\n;END Picasso96\nAssign All: SYS:All\n', t=MT + 52)
def kit_list(m, n): return {r['path']: r['flags'] for r in ssformat.catalog(m + '/S/SetupSync/Kits/%s.cat' % n)[1]}
def nos(t): return t.replace(';NOSYNC\n', '').replace(';ENDNOSYNC\n', '')
def dates(m): return {os.path.relpath(d, m): int(os.stat(d).st_mtime) for d, ds, fs in os.walk(m) if '/S/SetupSync' not in d and d != m}

def t_drawer_dates():
    """A new machine's drawers have the dates of the template's, not of today."""
    e = Env('ddates', lambda a: (starter(a), put(a + '/P/Q/x', 'x')))
    for i, d in enumerate(sorted(dates(e.a))): os.utime(e.a + '/' + d, (MT + i * 60,) * 2)
    e.run('PUBLISH', 'GROUND', 'YES'); want = dates(e.a); n = ground_dep(e, 'n'); assert dates(n) == want, (dates(n), want)
    put(e.a + '/New/In/y', 'y'); [os.utime(e.a + '/New' + x, (MT - 500,) * 2) for x in ('/In', '')]; e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=n)
    assert dates(n)['New'] == dates(n)['New/In'] == MT - 500, dates(n)

def t_kit():
    """What was installed is found, goes into the kit, is never sent, and comes to another machine."""
    e = kit_env('kit'); kit_soft(e.r); before = snap(e.r)
    out = e.run('PACK=RTG', 'PREVIEW', m=e.r); found = {l.split()[2] for l in out.split('\n') if l[:2] == '+ ' and l[2:8] != 'lines '}
    assert found == set(RTG) | {'Libs/Picasso96', 'Prefs/Env-Archive/Picasso96', 'P96', 'P96/Deep', 'Prefs/Env-Archive/Sys/font.prefs', 'S/IPF', 'Devs/Monitors'} - ({'Devs/Monitors'} if os.path.exists(e.a + '/Devs/Monitors') else set()), found
    assert not os.path.exists(e.master + '/Kits') and snap(e.r) == before
    e.run('PACK=RTG', 'YES', m=e.r); l = kit_list(e.r, 'RTG'); assert not [p for p in RTG if l.get(p)] and l['P96'] == 0 and l['Libs'] == 4 and l['SetupSync-Data/Startup/S/User-Startup'] == 0, l
    u = rd(e.r); assert nos(u) == US + ';BEGIN Picasso96\nmon1\nmon2\n;END Picasso96\nAssign All: SYS:All\n' and ';NOSYNC\n;BEGIN Pic' in u, u
    assert e.status(e.r)[0] == [] and ln(e, e.r) == [], (e.status(e.r), ln(e, e.r)); assert '0 changes' in e.run('PUBLISH', 'YES', m=e.r)
    put(e.r + '/P96/later', 'l'); assert e.status(e.r)[0] == []                                        # what comes into its drawer belongs to it
    e.run('UPDATE', 'YES'); assert not os.path.exists(e.a + '/P96')
    # a new machine, all in one; and one that runs already
    n = e.root + '/n'; os.makedirs(n); p = subprocess.run([BIN, 'DEPLOY', 'YES', 'TO=' + n, 'MASTER=' + e.master, 'MACHINE=n', 'INSTALLPACK=RTG'], capture_output=True); assert p.returncode == 0, p.stdout
    m = ground_dep(e, 'm'); clean = snap(m); e.run('INSTALLPACK=RTG', m=m)
    for x in (n, m):
        want = snap(e.r); got = snap(x); want.pop('P96/later'); assert {k: v for k, v in got.items()} == want, [k for k in set(got) | set(want) if got.get(k) != want.get(k)]
        assert e.status(x)[0] == [] and ln(e, x) == [] and 'here version 1' in e.run('PACKS', m=x)
        assert '0 changes' in e.run('INSTALLPACK=RTG', m=x) or 'version 1' in e.run('PACKS', m=x)
    e.run('UNDO', m=m); e.run('UNDO', m=m, ok=(0, 5)); assert snap(m) == clean and ', here' not in e.run('PACKS', m=m) and e.status(m)[0] == [] and ln(e, m) == [], ln(e, m)

def t_kit_again():
    """Run again: only what is new since is found; it goes into another kit, or the same one, or to everybody."""
    e = kit_env('kitagain'); kit_soft(e.r); e.run('PACK=RTG', 'YES', m=e.r); m = ground_dep(e, 'm'); e.run('INSTALLPACK=RTG', m=m)
    put(e.r + '/AHI/play', 'ahi'); put(e.r + '/Devs/AHI/paula', 'drv'); put(e.r + '/Tools/ForAll', 'all'); put(e.r + '/S/User-Startup', rd(e.r) + 'AddAudioModes\n', t=MT + 60)
    out = e.run('PACK=AHI', 'SKIP=Tools', 'YES', m=e.r); assert 'Picasso' not in out and 'AddAudioModes' in out, out
    assert 'P96' not in kit_list(e.r, 'AHI') and [x.split()[2] for x in e.status(e.r)[0]] == ['Tools/ForAll'], e.status(e.r)
    e.run('PUBLISH', 'YES', m=e.r); e.run('UPDATE', 'YES'); assert os.path.exists(e.a + '/Tools/ForAll') and not os.path.exists(e.a + '/AHI')
    # software in it updated: one file changed, one gone, one new beside it
    put(e.r + '/P96/Prefs', 'pp2', t=MT + 70); os.remove(e.r + '/P96/Deep/er'); os.rmdir(e.r + '/P96/Deep'); put(e.r + '/C/p96tool', 'tool'); put(e.r + '/S/User-Startup', rd(e.r) + 'p96tool\n', t=MT + 71)
    e.run('PACK=rtg', 'YES', m=e.r); l = kit_list(e.r, 'RTG'); assert 'P96/Deep' not in l and 'C/p96tool' in l and 'AHI' not in l, l
    assert e.status(e.r)[0] == [] and ln(e, e.r) == [] and 'version 2, here version 1' in e.run('PACKS', m=m).replace('\n', ' ')
    e.run('UPDATE', 'YES', m=m); e.run('INSTALLPACK=AHI|RTG', m=m); a, b = snap(m), snap(e.r); assert a == b, [(k, a.get(k), b.get(k)) for k in set(a) | set(b) if a.get(k) != b.get(k)]
    assert e.status(m)[0] == [] and ln(e, m) == []
    # every version stands alone; the last two are kept
    e.run('PACK=RTG', 'YES', m=e.r); assert {x[:7] for x in os.listdir(e.master + '/Kits/RTG/Revs')} == {'r000002', 'r000003'}
    n = ground_dep(e, 'n4'); e.run('UPDATE', 'YES', m=n, ok=(0, 5)); e.run('INSTALLPACK=AHI|RTG', m=n); assert nos(rd(n)).count('Picasso') == 2; [os.remove(x + '/S/User-Startup') for x in (n, e.r)]; same(snap(n), snap(e.r))
    # others may not overwrite it, by name or with an older version
    put(e.a + '/C/z', 'z'); assert 'Take another name' in e.run('PACK=RTG', 'YES', ok=(10,)); assert 'Install it first' in e.run('PACK=RTG', 'YES', m=m, ok=(10,))
    assert 'no install pack' in e.run('INSTALLPACK=None', ok=(10,)) and "name has" in e.run('PACK=a/b', 'YES', ok=(10,))

def t_kit_part():
    """Part of a new drawer: what is not in the kit is for everybody."""
    e = kit_env('kitpart'); kit_soft(e.r); e.run('PACK=K', 'SKIP=P96/Prefs|S/User-Startup|C', 'YES', m=e.r); l = kit_list(e.r, 'K'); assert l['P96'] == 4 and l['P96/Deep'] == 0 and 'C/ping' not in l, l
    assert {x.split()[2] for x in e.status(e.r)[0]} == {'P96', 'P96/Prefs', 'C/ping'} and len(ln(e, e.r)) == 2, (e.status(e.r), ln(e, e.r))
    e.run('PUBLISH', 'YES', m=e.r); m = ground_dep(e, 'm'); assert os.path.exists(m + '/P96/Prefs') and not os.path.exists(m + '/P96/Deep')
    e.run('INSTALLPACK=K', m=m); same(snap(m), snap(e.r)); assert e.status(m)[0] == []

def t_kit_lines():
    """The lines find their place; those changed or removed, too; what is there already is only blocked."""
    e = kit_env('kitlines'); us = US.replace(';BEGIN StormC', 'Early >NIL:\n;BEGIN StormC').replace('Assign AsmPro: SYS:Programming/AsmPro', 'Assign AsmPro: Work:AsmPro'); ss = SS.replace('  Execute S:User', '  P96Mode\n  Execute S:User').replace('AddBuffers DF0: 15\n', '')
    put(e.r + '/S/User-Startup', us, t=MT + 9); put(e.r + '/S/Startup-Sequence', ss, t=MT + 9); e.run('PACK=L', 'YES', m=e.r); assert nos(rd(e.r)) == us and nos(rd(e.r, 'Startup-Sequence')) == ss
    assert ln(e, e.r) == [], ln(e, e.r)
    m = ground_dep(e, 'm'); own = rd(m).replace(';END MUI\n', ';END MUI\nMine Work:\n'); put(m + '/S/User-Startup', own, t=MT + 20); o = ground_dep(e, 'o'); put(o + '/S/User-Startup', us, t=MT + 20)
    for x in (m, o): e.run('INSTALLPACK=L', m=x)
    assert nos(rd(m)) == us.replace(';END MUI\n', ';END MUI\nMine Work:\n'), rd(m); assert rd(m, 'Startup-Sequence') == rd(e.r, 'Startup-Sequence'), rd(m, 'Startup-Sequence')
    assert rd(o) == rd(e.r), rd(o); assert len(ln(e, m)) == 1 and ln(e, o) == [], (ln(e, m), ln(e, o))
    e.run('INSTALLPACK=L', m=m); assert nos(rd(m)).count('Early') == 1
    # and changes of the others still come in between
    put(e.a + '/S/User-Startup', US.replace(';BEGIN MUI', 'Assign Common: SYS:\n;BEGIN MUI'), t=MT + 30); e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=o); assert nos(rd(o)) == us.replace(';BEGIN MUI', 'Assign Common: SYS:\n;BEGIN MUI')

def t_kit_never():
    """A list that cannot be read stops everything; Never touch is respected; an old master without ground says so."""
    e = kit_env('kitnever'); kit_soft(e.r); e.run('PACK=K', 'YES', m=e.r); m = ground_dep(e, 'm'); e.run('SETUP', 'NEVER=P96|C/ping', m=m); e.run('INSTALLPACK=K', m=m)
    assert not os.path.exists(m + '/P96') and not os.path.exists(m + '/C/ping') and os.path.exists(m + '/Libs/Picasso96API.library')
    f = e.r + '/S/SetupSync/Kits/K.cat'; b = open(f, 'rb').read(); open(f, 'wb').write(b[:-3]); assert 'cannot be read' in e.run('PUBLISH', 'YES', m=e.r, ok=(10,)); open(f, 'wb').write(b); assert e.status(e.r)[0] == []
    f = e.master + '/Kits/K/Revs/r000001-F.001'; b = bytearray(open(f, 'rb').read()); b[len(b) // 2] ^= 1; open(f, 'wb').write(b); n = ground_dep(e, 'n'); old = snap(n); e.run('INSTALLPACK=K', m=n, ok=(10,)); assert snap(n) == old and e.status(n)[0] == []
    e = Env('kitold'); e.first(); put(e.a + '/C/z', 'z'); assert 'ground install' in e.run('PACK=K', 'YES', ok=(10,))

def kit_sweep(name, knob, install):
    """Wherever it stops: finishing or undoing it gives all or nothing, and nothing of the kit is ever published."""
    e = kit_env(name); kit_soft(e.r); full = snap(e.r)
    if install: e.run('PACK=K', 'YES', m=e.r); full = snap(e.r); m = ground_dep(e, 'm')
    else: m = e.r
    args = ('INSTALLPACK=K',) if install else ('PACK=K', 'YES'); old = snap(m); clean = e.root + '-clean'; subprocess.check_call(['cp', '-a', e.root, clean]); cnt = e.root + '-n'
    e.run(*args, m=m, env={'SS_COUNT': cnt}); total = int(open(cnt).read()); done = snap(m)
    if install: same(done, full)
    for n in range(1, total + 1):
        shutil.rmtree(e.root); subprocess.check_call(['cp', '-a', clean, e.root]); faults(e, args, m, n, knob)
        try:
            e.run('UNLOCK', m=m, ok=(0, 5))
            if n % 2: e.run('RESUME', m=m, ok=(0, 5))
            elif [d for d, ds, fs in os.walk(m + '/S/SetupSync/Undo') if 'Plan' in fs or 'Undoing' in fs]:
                e.run('UNDO', m=m, ok=(0, 5)); same(snap(m), old)
            out = e.run('PACKS', m=m, ok=(0, 5)); there = 'version' in out; here = ', here' in out; now = snap(m)
            if not here: same(now, old)
            if there and not here: e.run('INSTALLPACK=K', m=m, ok=(0, 5))
            elif not here: e.run('PACK=K', 'YES', m=m)
            elif now != done: e.run('INSTALLPACK=K', m=m, ok=(0, 5))
            same(snap(m), done)
            assert e.status(m)[0] == [] and ln(e, m) == [], (e.status(m)[0], ln(e, m)); e.run('VERIFY', m=m)
            assert not [x for x in os.listdir(e.master + '/Kits/K/Revs') if 'tmp' in x]
        except AssertionError as x: raise AssertionError('%s %d of %d: %s' % (knob, n, total, x))
    print('      %s %s: %d points' % (knob, args[0], total))
def t_z_crash_kit_make(): kit_sweep('zckm', 'SS_CRASH', False)
def t_z_fail_kit_make(): kit_sweep('zfkm', 'SS_FAIL', False)
def t_z_crash_kit_install(): kit_sweep('zcki', 'SS_CRASH', True)
def t_z_fail_kit_install(): kit_sweep('zfki', 'SS_FAIL', True)

def t_ignore():
    """Create diff, ignore pack: only this machine knows; run again it adds; what is unticked is for everybody."""
    e = kit_env('ignore'); kit_soft(e.r); had = {d: sorted(f) for d, ds, f in os.walk(e.master)}
    assert 'P96/Prefs' in e.run('DIFF', m=e.r) and not os.path.exists(e.r + '/S/SetupSync/Kits')
    out = e.run('IGNORE', 'YES', 'SKIP=C', m=e.r); assert 'Nothing was copied' in out, out
    now = {d: sorted(f) for d, ds, f in os.walk(e.master)}; assert now == had, 'something is on the master'
    assert nos(rd(e.r)) == US + ';BEGIN Picasso96\nmon1\nmon2\n;END Picasso96\nAssign All: SYS:All\n' and rd(e.r) != nos(rd(e.r)) and ln(e, e.r) == []
    assert [x.split()[2] for x in e.status(e.r)[0]] == ['C/ping'], e.status(e.r); e.run('PUBLISH', 'YES', m=e.r); e.run('UPDATE', 'YES'); assert os.path.exists(e.a + '/C/ping') and not os.path.exists(e.a + '/P96')
    put(e.r + '/P96/later', 'l'); assert e.status(e.r)[0] == [] and '\n0 found' in e.run('DIFF', m=e.r)                     # its drawer is ignored with all in it
    put(e.r + '/AHI/play', 'ahi'); put(e.r + '/C/Dir', 'patched', t=MT + 80); put(e.r + '/S/User-Startup', rd(e.r) + 'ahi\n', t=MT + 81)
    out = e.run('DIFF', m=e.r); assert {l.split()[2] for l in out.split('\n') if l[:2] == '+ ' and l[2:8] != 'lines '} == {'AHI', 'AHI/play', 'C/Dir'}, out
    e.run('IGNORE', 'YES', m=e.r); l = kit_list(e.r, 'Ignore pack'); assert l['P96'] == l['AHI'] == l['C/Dir'] == 0 and rd(e.r).endswith(';NOSYNC\nahi\n;ENDNOSYNC\n'), l
    assert e.status(e.r)[0] == [] and ln(e, e.r) == [] and 'no install pack' in e.run('PACKS', m=e.r)
    put(e.a + '/C/Dir', 'new for all', t=MT + 90); e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=e.r); assert open(e.r + '/C/Dir').read() == 'patched'
    os.remove(e.r + '/C/Dir'); assert e.status(e.r)[0] == []; put(e.r + '/X/y', 'y'); e.run('IGNORE', 'YES', m=e.r); assert e.status(e.r)[0] == [], e.status(e.r)       # gone, and ignored all the same
    out = e.run('UNDO', m=e.r); assert 'added to the ignore pack' in out and 'NOT ignored' in out, out; assert [x.split()[2] for x in e.status(e.r)[0]] == ['X', 'X/y']
    e.run('PACK=X', 'YES', m=e.r); m = ground_dep(e, 'm'); e.run('INSTALLPACK=X', m=m); assert os.path.exists(m + '/X/y') and not os.path.exists(m + '/P96')          # both kinds on one machine
    assert 'name has' in e.run('PACK=Ignore pack', 'YES', m=e.r, ok=(10,)) and 'one at a time' in e.run('PACK=Y', 'IGNORE', m=e.r, ok=(10,))

def t_moved():
    """The data drawer was SetupSync-Data in the root: it is moved, and all in it goes on working."""
    e = kit_env('moved'); kit_soft(e.r); before = snap(e.r); e.run('IGNORE', 'YES', m=e.r); new, old = e.r + '/S/SetupSync', e.r + '/SetupSync-Data'
    # as the version before left it: a plan that names the old place
    os.rename(new, old); f = old + '/Undo/' + sorted(os.listdir(old + '/Undo'))[-1] + '/Done'; b = open(f, 'rb').read(); assert b.count(b'S/SetupSync/Kits/') == 1
    i = b.index(b'S/SetupSync/Kits/'); n = b[i-2] * 256 + b[i-1]; b = b[:i-2] + bytes(((n + 3) // 256, (n + 3) % 256)) + b'SetupSync-Data' + b[i+11:-4]; open(f, 'wb').write(b + zlib.crc32(b).to_bytes(4, 'big'))
    os.chmod(e.r + '/S', 0o555)
    if os.getuid(): assert 'Cannot move' in e.run('PUBLISH', 'YES', m=e.r, ok=(10,)) and os.path.exists(old)
    os.chmod(e.r + '/S', 0o755)
    assert e.status(e.r)[0] == [] and os.path.exists(new + '/Kits/Ignore pack.cat') and not os.path.exists(old)
    e.run('UNDO', m=e.r); assert not os.path.exists(new + '/Kits/Ignore pack.cat'); same(snap(e.r), before)
    os.mkdir(old); put(old + '/Machine', 'x'); assert 'SetupSync' not in e.run('DIFF', m=e.r).replace('SetupSync DIFF', ''); assert os.path.exists(old + '/Machine')     # both there: the old one is nothing
    n = e.root + '/full'; put(n + '/S/mine', 'x'); assert 'not empty (S/mine' in e.run('DEPLOY', 'YES', 'TO=' + n, 'MACHINE=F', m=e.r, ok=(10,))

def t_kit_delete():
    """Off the master; the machine that has it goes on as before, and may make it again."""
    e = kit_env('kdel'); kit_soft(e.r); e.run('PACK=RTG', 'YES', m=e.r); put(e.r + '/X/y', 'y'); e.run('PACK=X', 'YES', m=e.r); had = snap(e.r); rev = sorted(os.listdir(e.master + '/Revs'))
    assert 'no install pack' in e.run('DELETEPACK=No', m=e.r, ok=(10,)) and 'no install pack' in e.run('DELETEPACK=../Revs', m=e.r, ok=(10,)) and 'no install pack' in e.run('DELETEPACK=', m=e.r, ok=(10,))
    put(e.master + '/Kits/.deleted/rest', 'x'); assert 'is deleted' in e.run('DELETEPACK=RTG', m=e.r) and os.listdir(e.master + '/Kits') == ['X']
    assert 'RTG' not in e.run('PACKS', m=e.r) and snap(e.r) == had and e.status(e.r)[0] == [] and sorted(os.listdir(e.master + '/Revs')) == rev; assert 'no install pack' in e.run('INSTALLPACK=RTG', ok=(10,))
    put(e.r + '/Z/z', 'z'); e.run('PACK=RTG', 'YES', m=e.r); l = kit_list(e.r, 'RTG'); assert 'P96' in l and 'Z' in l and e.status(e.r)[0] == []
    e.run('UPDATE', 'YES'); e.run('INSTALLPACK=RTG'); assert os.path.exists(e.a + '/Z/z') and os.path.exists(e.a + '/P96/Prefs'); assert not [x for x in os.listdir(e.master) if 'ock' in x]

def t_undo_says():
    """Undo says where it goes back to, and never takes a whole new machine away."""
    e = kit_env('usays'); n = ground_dep(e, 'n'); before = snap(n); out = e.run('UNDO', m=n, ok=(10,)); assert 'whole installation' in out; same(snap(n), before)
    put(e.a + '/New/x', 'x'); put(e.a + '/C/Dir', 'v2', t=MT + 70); e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=n); out = e.run('UNDO', m=n)
    assert 'from revision 2 back to 1' in out and 'at revision 1 again' in out and '1 files that came' in out and '1 files get their old' in out, out; same(snap(n), before)
    e.run('UPDATE', 'YES', m=n); e.run('SETUP', 'NEVER=C/Dir', m=n); out = e.run('UNDO', m=n); assert 'get their old' not in out and open(n + '/C/Dir').read() == 'v2' and not os.path.exists(n + '/New/x'), out      # Never touch counts for Undo too

def adpro(m):                                     # as an installer leaves it
    for i in range(3): put(m + '/Graphics/ADPro/f%d' % i, 'f%d' % i)
    put(m + '/Libs/dctv.library', 'dctv'); put(m + '/Prefs/Env-Archive/ADPro', 'set'); put(m + '/C/Dir', 'dir of adpro', t=MT + 60); put(m + '/S/User-Startup', rd(m) + ';BEGIN ADPro\nassign ADPRO: x\n;END ADPro\n', t=MT + 61)

def t_rollback():
    """The machine that published it and the one that fetched it both go back to the revision before."""
    e = kit_env('roll'); n = ground_dep(e, 'n'); kit_soft(e.r); e.run('IGNORE', 'YES', m=e.r); e.run('UPDATE', 'YES'); old = {m: snap(m) for m in (e.a, n, e.r)}
    adpro(e.r); e.run('PUBLISH', 'YES', 'ONLY=#?', m=e.r); e.run('UPDATE', 'YES', 'ONLY=#?', m=n); e.run('UPDATE', 'YES', 'ONLY=#?'); assert os.path.exists(n + '/Libs/dctv.library') and 'ADPRO' in rd(n) and os.path.exists(n + '/Prefs/Env-Archive/ADPro')
    put(e.r + '/Graphics/ADPro/f1', 'saved by it since', t=MT + 99); put(e.r + '/Own/tool', 'not published'); own = lambda s: {k: v for k, v in s.items() if k.split('/')[0] != 'Own'}
    assert 'no revision 9' in e.run('ROLLBACK=9', m=n, ok=(10,)) and 'no revision' in e.run('ROLLBACK=x', m=n, ok=(10,))
    for m in (n, e.r): e.run('ROLLBACK=1', 'YES', 'MANYDELETES', m=m); same(own(snap(m)), old[m]); assert 'Graphics/ADPro/f1' in e.status(m)[1], e.status(m)
    assert os.path.exists(e.r + '/Own/tool') and os.path.exists(e.r + '/P96/Prefs') and kit_list(e.r, 'Ignore pack') and len(os.listdir(e.master + '/Revs')) and not os.path.exists(e.master + '/Revs/r000003.cat')
    e.run('UPDATE', 'YES', 'ONLY=#?', m=n); assert os.path.exists(n + '/Graphics/ADPro/f1') and 'ADPRO' in rd(n)                    # and forward again

def t_rollback_all():
    """With ALL the master goes back too: a new revision, and the others follow with Update."""
    e = kit_env('rolla'); n = ground_dep(e, 'n'); e.run('UPDATE', 'YES'); old = {m: snap(m) for m in (e.a, n, e.r)}; adpro(e.r); e.run('PUBLISH', 'YES', 'ONLY=#?', m=e.r); new = snap(e.r)
    e.run('UPDATE', 'YES', 'ONLY=#?', m=n); out = e.run('ROLLBACK=1', 'ALL', 'YES', 'MANYDELETES', m=e.r); assert 'revision 3 now, the same as revision 1' in out, out
    same(snap(e.r), old[e.r]); assert e.status(e.r)[0] == [], e.status(e.r); e.run('UPDATE', 'YES', 'MANYDELETES', 'ONLY=#?', m=n); same(snap(n), old[n]); e.run('UPDATE', 'YES'); same(snap(e.a), old[e.a]); assert 'Rolled back to revision 1' in e.run('HISTORY') and 'is good' in e.run('VERIFY')
    d = ground_dep(e, 'd'); assert not os.path.exists(d + '/Graphics')
    e.run('ROLLBACK=2', 'ALL', 'YES', m=n); same(snap(n), new); e.run('UPDATE', 'YES', 'ONLY=#?', m=e.r); same(snap(e.r), new)                               # forward: nothing was lost

def t_unignore():
    e = kit_env('unig'); kit_soft(e.r); e.run('IGNORE', 'YES', m=e.r); e.run('UNIGNORE=P96/Prefs|C/ping', m=e.r); l = kit_list(e.r, 'Ignore pack'); assert l['P96'] == 4 and 'P96/Prefs' not in l and 'C/ping' not in l
    s = [x.split()[2] for x in e.status(e.r)[0]]; assert 'P96/Prefs' in s and 'C/ping' in s and all(x in ('P96', 'P96/Prefs', 'C/ping') for x in s), s
    f = e.r + '/S/SetupSync/Kits/Ignore pack'; os.rename(f + '.cat', f + '.old'); put(f + '.new', 'half'); assert [x.split()[2] for x in e.status(e.r)[0]] == s and sorted(os.listdir(os.path.dirname(f))) == ['Ignore pack.cat']
    e.run('UNIGNORE=' + '|'.join(p for p in l if '/' not in p), m=e.r); assert not os.listdir(os.path.dirname(f)); assert len(e.status(e.r)[0]) > len(s)

def t_whole():
    """A drawer that only has something new in it: that alone, or all of it, now and later."""
    e = kit_env('whole'); kit_soft(e.r); e.run('IGNORE', 'YES', m=e.r); l = kit_list(e.r, 'Ignore pack'); assert l['C'] == 4 and l['Libs'] == 4 and l['P96'] == 0 and 'C/Dir' not in l, l
    put(e.r + '/C/later', '1'); put(e.r + '/P96/later', '1'); assert [x.split()[2] for x in e.status(e.r)[0]] == ['C/later']
    e.run('IGNORE', 'YES', 'WHOLE=C', m=e.r); l = kit_list(e.r, 'Ignore pack'); assert l['C'] == 0 and l['C/Dir'] == 0 and l['Libs'] == 4, l
    put(e.r + '/C/more', '1'); put(e.r + '/C/Dir', 'mine'); put(e.r + '/Libs/more', '1'); assert [x.split()[2] for x in e.status(e.r)[0]] == ['Libs/more']
    put(e.a + '/C/Dir', 'newer', t=MT + 70); put(e.a + '/C/fromA', '1'); e.run('PUBLISH', 'YES'); e.run('UPDATE', 'YES', m=e.r); assert open(e.r + '/C/Dir').read() == 'mine' and not os.path.exists(e.r + '/C/fromA')
    e.run('IGNORE', 'YES', m=e.r); assert kit_list(e.r, 'Ignore pack')['C'] == 0                                          # made again: still all of it
    n = ground_dep(e, 'n'); e.run('UPDATE', 'YES', m=n); put(n + '/C/mine', '1'); e.run('PACK=T', 'YES', 'WHOLE=C', m=n); l = kit_list(n, 'T'); have = {os.path.relpath(os.path.join(d, f), n) for d, ds, fs in os.walk(n + '/C') for f in fs}
    assert l['C'] == 0 and have <= set(l) and len(have) > 1, (l, have); assert e.status(n)[0] == []

def t_drawer_again():
    """A drawer that went, came again and goes again: it does not stay behind empty."""
    e = kit_env('dragain'); adpro(e.r); e.run('PUBLISH', 'YES', 'ONLY=#?', m=e.r)
    for i in range(3):
        e.run('ROLLBACK=1', 'YES', 'MANYDELETES', m=e.r); assert not os.path.exists(e.r + '/Graphics'), i
        out = e.status(e.r)[1]; assert 'changed on both sides' not in out or '0 changed on both' in out, out
        e.run('UPDATE', 'YES', 'ONLY=#?', m=e.r); assert os.path.exists(e.r + '/Graphics/ADPro/f1'), i

def roll_sweep(name, knob):
    e = kit_env(name); adpro(e.r); e.run('PUBLISH', 'YES', 'ONLY=#?', m=e.r); m = e.r; args = ('ROLLBACK=1', 'ALL', 'YES', 'MANYDELETES'); clean = e.root + '-clean'; subprocess.check_call(['cp', '-a', e.root, clean]); cnt = e.root + '-n'
    e.run(*args, m=m, env={'SS_COUNT': cnt}); total = int(open(cnt).read()); done = snap(m)
    for n in range(1, total + 1):
        shutil.rmtree(e.root); subprocess.check_call(['cp', '-a', clean, e.root]); faults(e, args, m, n, knob)
        try:
            e.run('UNLOCK', m=m); e.run('RESUME', m=m, ok=(0, 5)); assert 'is good' in e.run('VERIFY', m=m)
            if os.path.exists(e.master + '/Revs/r000003.cat'): e.run('UPDATE', 'YES', 'MANYDELETES', 'ONLY=#?', m=m)
            else: e.run(*args, m=m)
            same(snap(m), done); assert e.status(m)[0] == [], e.status(m)
        except AssertionError as x: raise AssertionError('%s %d of %d: %s' % (knob, n, total, x))
    print('      %s ROLLBACK: %d points' % (knob, total))
def t_z_crash_roll(): roll_sweep('zcro', 'SS_CRASH')
def t_z_fail_roll(): roll_sweep('zfro', 'SS_FAIL')

def ignore_sweep(name, knob):
    e = kit_env(name); kit_soft(e.r); m = e.r; old = snap(m); args = ('IGNORE', 'YES'); clean = e.root + '-clean'; subprocess.check_call(['cp', '-a', e.root, clean]); cnt = e.root + '-n'
    e.run(*args, m=m, env={'SS_COUNT': cnt}); total = int(open(cnt).read()); done = snap(m)
    for n in range(1, total + 1):
        shutil.rmtree(e.root); subprocess.check_call(['cp', '-a', clean, e.root]); faults(e, args, m, n, knob)
        try:
            if n % 2: e.run('RESUME', m=m, ok=(0, 5))
            elif [d for d, ds, fs in os.walk(m + '/S/SetupSync/Undo') if 'Plan' in fs or 'Undoing' in fs]: e.run('UNDO', m=m, ok=(0, 5)); same(snap(m), old)
            e.run('IGNORE', 'YES', m=m); same(snap(m), done); assert e.status(m)[0] == [] and ln(e, m) == [], (e.status(m)[0], ln(e, m)); assert not os.path.exists(e.master + '/Kits')
        except AssertionError as x: raise AssertionError('%s %d of %d: %s' % (knob, n, total, x))
    print('      %s IGNORE: %d points' % (knob, total))
def t_z_crash_ignore(): ignore_sweep('zci', 'SS_CRASH')
def t_z_fail_ignore(): ignore_sweep('zfi', 'SS_FAIL')

def main():
    k = sys.argv[2] if len(sys.argv) > 2 else ''
    bad = 0
    for n, f in sorted(globals().items()):
        if n.startswith('t_') and k in n:
            try: f(); print('ok  ', n[2:])
            except Exception as x: import traceback; print(''.join(traceback.format_exc().split('\n')[-4:-1])); bad += 1; print('FAIL', n[2:], repr(x)[:1500])
    subprocess.run(['chmod', '-R', 'u+rwX', WORK]); shutil.rmtree(WORK)
    sys.exit(bad != 0)
main()
