#!/usr/bin/env python3
"""tools/package.py: a package is read here by the independent reader and by SetupSync itself."""
import functools, http.server, os, shutil, subprocess, sys, tempfile, threading
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import ssformat
BIN = os.path.join(HERE, '..', 'host', 'setupsync'); TOOL = os.path.join(HERE, '..', 'tools', 'package.py')
W = tempfile.mkdtemp(prefix='sspkg-'); T = [1700000000]
class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): pass
    def send_head(self):
        for start, code in (('/moved/', 301), ('/login/', 401)):
            if self.path.startswith(start): self.send_response(code); self.send_header('Location', '/x/'); self.end_headers(); return None
        return super().send_head()
web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=W + '/www')); threading.Thread(target=web.serve_forever, daemon=True).start()
URL = 'http://127.0.0.1:%d/' % web.server_port

def put(p, data, comment=None, prot=None):
    p = W + '/' + p; os.makedirs(os.path.dirname(p), exist_ok=True); T[0] += 10
    open(p, 'wb').write(data if isinstance(data, bytes) else data.encode('latin-1')); os.utime(p, (T[0], T[0]))
    if comment: os.setxattr(p, 'user.amiga.comment', comment.encode('latin-1'))
    if prot is not None: os.setxattr(p, 'user.amiga.prot', b'%08x' % prot)
def get(p): return open(W + '/' + p, 'rb').read()
def has(p): return os.path.exists(W + '/' + p)
def ss(m, *a, master='nas', ok=(0,)):
    p = subprocess.run([BIN, *a, ('TO=' if a[0] == 'DEPLOY' else 'SYS=') + W + '/' + m, 'MASTER=' + W + '/' + master, 'MACHINE=' + m], capture_output=True)
    assert p.returncode in ok, (a, p.stdout + p.stderr); return (p.stdout + p.stderr).decode('latin-1')
def tool(*a, ok=True, ask='', cfg='cfg'):
    p = subprocess.run([sys.executable, TOOL, W + '/' + cfg, *a], capture_output=True, input=ask.encode(), cwd=W)
    out = (p.stdout + p.stderr).decode(); assert (p.returncode == 0) == ok and 'Traceback' not in out, out; return out
def cfg(file='cfg', **k):
    d = dict(name='Test Disk', master=W + '/nas', build=W + '/build', upload=W + '/www/x', address=URL + 'x', exclude='\n Secret\n #?.key\n S/Own-Startup', ignore='\n Devs/NetInterfaces', split='1')
    d.update(k); open(W + '/' + file, 'w').write('[package]\n# a comment\n' + ''.join('%s = %s\n' % x for x in d.items()))
def files(top, skip=('S/SetupSync',)):
    out = {}
    for d, ds, fs in os.walk(W + '/' + top):
        for f in fs:
            r = os.path.relpath(os.path.join(d, f), W + '/' + top)
            if not r.startswith(skip): out[r] = open(os.path.join(d, f), 'rb').read()
    return out
def cat(n, top='build'): return {r['path']: r for r in ssformat.catalog('%s/%s/Revs/r%06d.cat' % (W, top, n))[1]}

try:
    # A template with a ground install.
    os.makedirs(W + '/nas'); big = os.urandom(700000)
    put('t/C/Dir', 'dir'); put('t/Libs/version.library', b'\0\0Hversion.library\0version 45.1 (1.1.2005)\0'); put('t/Libs/a.library', big); put('t/Libs/b.library', big[::-1])
    put('t/S/Startup-Sequence', 'boot\n'); put('t/S/User-Startup', 'one\n;NOSYNC\nhere\n;ENDNOSYNC\ntwo\n'); put('t/E/Empty', ''); put('t/Tools/\xe5\xe4', 'x', 'comment \xf6', 0x40)
    put('t/Secret/x', 'private words'); put('t/Tools/Prog.key', 'KEYDATA'); put('t/S/Own-Startup', 'password=hidden1'); put('t/Devs/NetInterfaces/eth', 'address 1'); put('t/Tools/conf', 'user=me\nPassword = hunter2\n')
    cfg(); assert 'Cannot read the master' in tool('preview', ok=False)
    ss('t', 'PUBLISH', 'YES', 'MANYDELETES'); assert 'no ground install' in tool('release', '--yes', ok=False) and not has('build')
    ss('t', 'PUBLISH', 'GROUND', 'YES'); nas = files('nas', ('-',))

    out = tool('preview'); assert 'release 1' in out and not has('build'), out
    assert 'Tools/conf  (holds something' in out and 'NetInterfaces/eth  (usually private' in out and 'hunter2' not in out and 'Prog.key' not in out, out
    out = tool('release', ask='n\n'); assert 'Nothing was made' in out and not has('build')
    tool('release', '--yes', '-m', 'First \xe5'); assert files('build', ('.setupsync',)) == files('www/x', ('-',)) and files('nas', ('-',)) == nas
    p = get('www/x/Package').decode('latin-1').split('\n'); assert p[0] == 'SetupSync package 1' and p[1] == 'Name=Test Disk' and p[3:5] == ['Address=' + URL + 'x/', 'Ignore=Devs/NetInterfaces'] and p[5].startswith('Release=1 20') and p[5].endswith(' First \xe5') and p[6:] == ['End', ''], p
    everything = b''.join(files('www', ('-',)).values()); assert not [x for x in (b'KEYDATA', b'private words', b'hidden1', b'Secret', b'Prog.key', b'Own-Startup', W.encode()) if x in everything]
    assert len([x for x in os.listdir(W + '/build/Revs') if '-F.' in x]) == 2                              # split at 1 MB
    for r in cat(1).values():
        if r['type'] == 1: assert ssformat.data(W + '/build', r) == (b'one\ntwo\n' if r['path'][-22:] == 'Startup/S/User-Startup' else get('t/' + os.fsdecode(r['path'].encode('latin-1')).replace('SetupSync-Data/Startup/', ''))), r['path']

    # SetupSync itself installs a disk from it.
    want = {k: v for k, v in files('t').items() if k not in ('Secret/x', 'Tools/Prog.key', 'S/Own-Startup')}
    web = files('www', ('-',)); os.makedirs(W + '/f1'); ss('f1', 'DEPLOY', 'YES', master='www/x'); assert files('f1') == want, set(files('f1')) ^ set(want)
    assert os.getxattr(W + '/f1/Tools/\xe5\xe4', 'user.amiga.comment') == 'comment \xf6'.encode('latin-1') and int(os.getxattr(W + '/f1/Tools/\xe5\xe4', 'user.amiga.prot'), 16) == 0x40
    assert 'is good' in ss('f1', 'VERIFY', master='www/x')

    # Release 2: only what changed. Two revisions of the master at once; the first is never seen.
    assert 'Nothing is new' in tool('release', '--yes')
    put('t/C/Oops', 'by mistake'); ss('t', 'PUBLISH', 'YES', 'MANYDELETES'); os.remove(W + '/t/C/Oops'); put('t/C/New', 'new'); put('t/C/Dir', 'dir 2'); os.remove(W + '/t/Tools/conf'); put('t/S/User-Startup', 'one\n;NOSYNC\nhere\n;ENDNOSYNC\ntwo\nthree\n')
    ss('t', 'PUBLISH', 'YES', 'MANYDELETES', 'COMMENT=Better Dir'); one = files('build')
    out = tool('preview'); assert 'new         C/New' in out and 'changed     C/Dir' in out and 'deleted     Tools/conf' in out and 'Oops' not in out, out
    tool('release', '--yes'); now = files('build'); assert all(now[k] == v for k, v in one.items() if k != 'Package') and b'Better Dir' in now['Package']
    assert sum(len(v) for k, v in now.items() if '000002-F' in k) < 1000 and b'by mistake' not in b''.join(now.values())
    tool('check'); assert 'Better Dir' in tool('list')
    put('f1/Mine', 'my own'); put('f1/Devs/NetInterfaces/eth', 'address 9')
    ss('f1', 'UPDATE', 'YES', 'MANYDELETES', master='www/x', ok=(0, 5)); f = files('f1'); assert f['C/Dir'] == b'dir 2' and f['C/New'] == b'new' and f['S/User-Startup'] == get('t/S/User-Startup') and 'Tools/conf' not in f and f['Mine'] == b'my own' and f['Devs/NetInterfaces/eth'] == b'address 9'
    os.makedirs(W + '/f2'); ss('f2', 'DEPLOY', 'YES', master='www/x'); assert files('f2')['C/Dir'] == b'dir 2' and files('f2')['S/User-Startup'] == get('t/S/User-Startup')
    assert 'lines       S/User-Startup' in out and out.count('User-Startup') == 1, out
    # A package that starts later than the ground install has the startup lines published since.
    cfg('c1', build=W + '/late', upload=''); tool('release', '--yes', cfg='c1'); assert not has('late/Revs/r000002.cat')
    os.makedirs(W + '/f4'); ss('f4', 'DEPLOY', 'YES', master='late'); assert files('f4') == files('f2')
    assert '0 to fetch' in ss('f4', 'STATUS', master='late') or 'User-Startup' not in ss('f4', 'STATUS', master='late', ok=(0, 5))

    # SetupSync only fetches from it, and writes nothing there.
    www = files('www', ('-',)); assert not has('www/x/Machines')
    for c in (('PUBLISH',), ('PUBLISH', 'GROUND'), ('TAKEOUT=C',), ('PUTBACK=C',), ('ROLLBACK=1', 'ALL')): assert 'is a disk package' in ss('f1', *c, 'YES', master='www/x', ok=(10,)), c
    assert 'is a disk package' in ss('f1', 'UNLOCK', master='www/x', ok=(10,))
    ss('f1', 'ROLLBACK=1', 'YES', 'MANYDELETES', master='www/x', ok=(0, 5)); assert get('f1/C/Dir') == b'dir' and not has('f1/C/New') and get('f1/Mine') == b'my own'
    ss('f1', 'UPDATE', 'YES', 'MANYDELETES', master='www/x', ok=(0, 5)); assert get('f1/C/Dir') == b'dir 2' and files('www', ('-',)) == www
    # A release counts when Package names it, and a cut off or changed Package is refused.
    shutil.copytree(W + '/www/x', W + '/half'); shutil.copy(W + '/half/Revs/r000002.cat', W + '/half/Revs/r000003.cat'); assert 'aster: revision 2' in ss('f1', 'STATUS', master='half', ok=(0, 5))
    good = get('half/Package')
    for b in [good[:n] for n in range(0, len(good), 9)] + [good[:-1], good.replace(b'package 1', b'package 2'), good.replace(b'Release=2', b'Release=3'), good + b'x']:
        open(W + '/half/Package', 'wb').write(b); assert 'is damaged' in ss('f1', 'UPDATE', 'YES', master='half', ok=(10,)), b

    # The package's ignore list: installed, never changed after that; a new disk still gets the newest one.
    shutil.copytree(W + '/t', W + '/t2'); shutil.rmtree(W + '/t2/S/SetupSync'); os.makedirs(W + '/nas2'); put('t2/Tools/conf', 'v1'); put('t2/Tools/two', 'two v1'); ss('t2', 'PUBLISH', 'GROUND', 'YES', master='nas2')
    cfg('c8', master=W + '/nas2', build=W + '/b8', upload='', address='', ignore='\n Tools/conf', clock='ignore', name='Eight'); tool('release', '--yes', cfg='c8'); assert b'Clock=Ignore\nIgnore=Tools/conf\n' in get('b8/Package')
    def dep(m, ok=0):
        os.makedirs(W + '/' + m); p = subprocess.run([BIN, 'DEPLOY', 'YES', 'TO=' + W + '/' + m, 'MASTER=' + W + '/b8'], capture_output=True, env=dict(os.environ, AMIBACKUP_NOW='1978-01-01 00:07')); assert p.returncode == ok, p.stdout; return p.stdout.decode()
    out = dep('g1'); assert 'clock' not in out.lower() and b'Name=Eight\n' in get('g1/S/SetupSync/Machine'), out                # its own name, and nothing about 1978
    put('t2/Tools/conf', 'v2 longer'); put('t2/Tools/two', 'two v2'); put('t2/C/Dir', 'dir v3'); ss('t2', 'PUBLISH', 'YES', master='nas2'); tool('release', '--yes', cfg='c8')
    dep('g2'); assert get('g2/Tools/conf') == b'v2 longer' and 'revision 2   Master: revision 2' in ss('g2', 'STATUS', master='b8')
    # The user changed a file, but its size and date are what they were: it is found all the same, and asked about.
    s = os.stat(W + '/g1/Tools/two'); open(W + '/g1/Tools/two', 'w').write('MINE!!'); os.utime(W + '/g1/Tools/two', (s.st_atime, s.st_mtime))
    out = ss('g1', 'UPDATE', 'YES', master='b8', ok=(0, 5)); assert 'conflict   Tools/two' in out and 'Tools/conf' not in out, out
    assert get('g1/Tools/two') == b'MINE!!' and get('g1/Tools/conf') == b'v1' and get('g1/C/Dir') == b'dir v3'
    ss('g1', 'UPDATE', 'YES', 'CONFLICT=MASTER', master='b8', ok=(0, 5)); assert get('g1/Tools/two') == b'two v2' and get('g1/Tools/conf') == b'v1'
    for v in ('IGNORE', 'ASK'): ss('g1', 'SETUP', 'CLOCK=' + v, master='b8'); assert ('Clock=' + v.capitalize()).encode() in get('g1/S/SetupSync/Machine')
    ss('g1', 'SETUP', 'CLOCK=no', master='b8', ok=(10,)); cfg('c9', clock='maybe'); tool('preview', ok=False, cfg='c9'); cfg('c9', ignore=''.join('\n p%d' % i for i in range(65))); tool('preview', ok=False, cfg='c9')

    # Back to an old revision costs no data; the master started over is just another release.
    tool('release', '1', '--yes', '--no-upload'); assert not [x for x in os.listdir(W + '/build/Revs') if x.startswith('r000003-F')] and not has('www/x/Revs/r000003.cat')
    ss('t', 'PUBLISH', 'GROUND', 'YES'); tool('release', '--yes')
    tool('check'); ss('f1', 'UPDATE', 'YES', 'MANYDELETES', master='www/x', ok=(0, 5)); assert files('f1')['C/New'] == b'new' and b'started over' not in ss('f1', 'STATUS', master='www/x', ok=(0, 5)).encode()

    # Excluded later: who has it keeps it, a new disk does not get it.
    cfg(exclude='\n Secret\n #?.key\n S/Own-Startup\n C/New'); out = tool('release', '--yes'); assert 'taken out   C/New' in out and 'older releases still have' in out, out
    ss('f1', 'UPDATE', 'YES', 'MANYDELETES', master='www/x', ok=(0, 5)); os.makedirs(W + '/f3'); ss('f3', 'DEPLOY', 'YES', master='www/x'); assert has('f1/C/New') and not has('f3/C/New') and 'Nothing is new' in tool('release', '--yes')

    # Only the address changed.
    cfg(exclude='\n Secret\n #?.key\n S/Own-Startup\n C/New', address=URL + './x/'); n = len(os.listdir(W + '/build/Revs')); out = tool('release', '--yes'); assert 'No file is new' in out and b'/./x/' in get('www/x/Package') and len(os.listdir(W + '/build/Revs')) == n

    # Uploaded to one place, fetched from another.
    old = get('cfg').decode()
    for a, say in (('nothing/', '404'), ('moved/', '301'), ('login/', 'asks for a login')):
        open(W + '/c7', 'w').write(old.replace('/./x/', '/' + a)); out = tool('release', '--yes', cfg='c7', ok=a == 'login/'); assert say in out, out
    assert 'all ' in tool('release', '--yes')
    # The archive.
    tool('lha', W + '/d.lha')
    if shutil.which('lha'):
        os.makedirs(W + '/un'); subprocess.run(['lha', 'xqw=' + W + '/un', W + '/d.lha'], check=True, capture_output=True); assert files('un/Test Disk', ('-',)) == files('www/x', ('-',)), os.listdir(W + '/un')

    # What must be refused, and leave everything as it is.
    before = files('build', ('-',)), files('www', ('-',)), files('nas', ('-',))
    cfg('c2', build=W + '/build2'); assert 'Another package' in tool('release', '--yes', ok=False, cfg='c2')                    # it made its own, but uploaded nothing
    cfg('c3', build=W + '/www/x', master=W + '/nas'); put('other/Revs/r000001.cat', 'a master'); cfg('c4', build=W + '/other', upload=''); assert 'not empty' in tool('release', '--yes', ok=False, cfg='c4') and get('other/Revs/r000001.cat') == b'a master'
    cfg('c5', build=W + '/nas/pkg'); assert 'separate' in tool('release', '--yes', ok=False, cfg='c5')
    for k in (dict(name='a/b'), dict(name='\u0141'), dict(address='https://h/x'), dict(address='http://me:pw@h/x'), dict(split='0'), dict(colour='red')): cfg('c6', **k); tool('preview', ok=False, cfg='c6')
    put('nas/Lock', 'someone'); assert 'publishing' in tool('release', '--yes', ok=False); os.remove(W + '/nas/Lock')
    assert before == (files('build', ('-',)), files('www', ('-',)), files('nas', ('-',)))
    # An old copy of the build directory must not replace newer releases on the server.
    shutil.copytree(W + '/build', W + '/keep'); put('t/C/Dir', 'dir 9'); ss('t', 'PUBLISH', 'YES', 'MANYDELETES'); tool('release', '--yes'); shutil.rmtree(W + '/build'); os.rename(W + '/keep', W + '/build'); www = files('www', ('-',))
    put('t/C/Dir', 'another dir'); ss('t', 'PUBLISH', 'YES', 'MANYDELETES')
    assert 'has releases that are not in' in tool('release', '--yes', ok=False) and files('www', ('-',)) == www
    # A damaged master is found before anything is written.
    put('t/C/Dir', 'dir 10 dir 10'); ss('t', 'PUBLISH', 'YES', 'MANYDELETES'); v = [x for x in sorted(os.listdir(W + '/nas/Revs')) if '-F' in x][-1]; b = bytearray(get('nas/Revs/' + v)); b[b.index(b'dir 10')] ^= 1; open(W + '/nas/Revs/' + v, 'wb').write(b); build = files('build', ('-',))
    assert 'checksum' in tool('release', '--yes', ok=False) and files('build', ('-',)) == build
    # The example settings can be read.
    open(W + '/ex', 'wb').write(subprocess.check_output([sys.executable, TOOL, 'example'])); assert 'Cannot read the master' in tool('preview', ok=False, cfg='ex')
    print('ok   package')
finally: shutil.rmtree(W)
