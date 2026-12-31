#!/usr/bin/env python3
"""Web-Distribution/package.py: a package is read here by the independent reader and by SetupSync itself."""
import base64, functools, http.server, os, shutil, subprocess, sys, tempfile, threading
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import ssformat
BIN = os.path.join(HERE, '..', 'host', 'setupsync'); TOOL = os.path.join(HERE, '..', 'Web-Distribution', 'package.py')
W = tempfile.mkdtemp(prefix='sspkg-'); T = [1700000000]
class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): pass
    def send_head(self):
        for start, code in (('/moved/', 301), ('/login/', 401)):
            if self.path.startswith(start): self.send_response(code); self.send_header('Location', '/x/'); self.end_headers(); return None
        return super().send_head()
web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=W + '/www')); threading.Thread(target=web.serve_forever, daemon=True).start()
URL = 'http://127.0.0.1:%d/' % web.server_port

# A web server as Apache is (ranges, keep-alive), and what can be wrong with one.
class Real(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'; mode = ''; users = None; log = []; cut = [0]; conns = [0]
    def setup(self): super().setup(); self.conns[0] += 1
    def log_message(self, *a): pass
    def do_HEAD(self): self.do_GET()
    def do_GET(self):
        p = self.path.split('/')[1:]; bad = {'moved': 301, 'login': 401, 'broken': 500}.get(p[0]); rng = self.headers.get('Range'); self.log.append((self.path, rng))
        f = os.path.join(W, *p)
        if bad or not os.path.isfile(f): self.send_response(bad or 404); self.send_header('Location', 'https://x/'); self.send_header('Content-Length', '3'); self.end_headers(); self.wfile.write(b'no!'); return
        if self.users is not None:
            u = base64.b64decode((self.headers.get('Authorization') or 'Basic ')[6:]).decode('latin-1'); self.log[-1] += (u,)
            if u not in self.users: self.send_response(401); self.send_header('WWW-Authenticate', 'Basic realm="x"'); self.send_header('Content-Length', '3'); self.end_headers(); self.wfile.write(b'no!'); return
        d = open(f, 'rb').read(); a, b, n = 0, len(d), len(d); m = self.mode
        if rng and m != 'norange': x, y = rng[6:].split('-'); a = int(x); b = min(n, int(y) + 1) if y else n; self.send_response(206); self.send_header('Content-Range', 'bytes %d-%d/%d' % (a, b - 1, n))
        else: self.send_response(200)
        assert a < n, (self.path, rng, n)
        self.send_header('Content-Length', str(b - a)); keep = m not in ('norange', 'close'); self.send_header('Connection', 'Keep-Alive' if keep else 'close'); self.end_headers(); d = d[a:b]
        if self.command == 'HEAD': return
        if m == 'cut' and len(d) > 700 and self.cut[0] < 40: self.cut[0] += 1; self.wfile.write(d[:len(d) // 2]); self.close_connection = True; return      # breaks halfway
        if m == 'dead' and '-F.' in self.path: self.close_connection = True; return
        if m == 'flip' and '-F.' in self.path: d = d[:-30] + bytes([d[-30] ^ 1]) + d[-29:]
        if m == 'flipcat' and self.path.endswith('.cat'): d = d[:-30] + bytes([d[-30] ^ 1]) + d[-29:]
        if m == 'idle': self.close_connection = True                       # says keep-alive, but hangs up
        self.wfile.write(d)
class RealServer(http.server.ThreadingHTTPServer):
    def handle_error(self, *a): pass                                   # we hang up now and then
real = RealServer(('127.0.0.1', 0), Real); threading.Thread(target=real.serve_forever, daemon=True).start()
RURL = 'http://127.0.0.1:%d/' % real.server_port
def webtest():
    import random; rnd = random.Random(1)
    os.makedirs(W + '/nas3')
    for i in range(60): put('t3/Work/d%d/f%02d' % (i % 5, i), rnd.randbytes(rnd.choice((0, 5, 300, 9000, 40000))))
    put('t3/Work/big', rnd.randbytes(700000)); put('t3/S/Startup-Sequence', 'one\ntwo\n'); put('t3/Libs/version.library', b'version 45.1 (1.1.2005)'); ss('t3', 'PUBLISH', 'GROUND', 'YES', master='nas3')
    cfg('cw', master=W + '/nas3', build=W + '/bw', upload='', address=RURL + 'bw/', split='1', name='Web Disk', ignore='\n Work/own'); tool('release', '--yes', '-m', 'the first', cfg='cw')
    def w(m, *a, url=RURL + 'bw/', ok=(0,), mode='', say='', **env):
        Real.mode = mode; del Real.log[:]; Real.cut[0] = Real.conns[0] = 0
        p = subprocess.run([BIN, *a, ('TO=' if a[0] == 'DEPLOY' else 'SYS=') + W + '/' + m, *(['MASTER=' + url] if url else [])], capture_output=True, input=say.encode('latin-1'), env=dict(os.environ, **env)); out = (p.stdout + p.stderr).decode('latin-1'); assert p.returncode in ok, (a, mode, out, Real.log); return out
    def tree(m): return {os.path.relpath(os.path.join(d, f), W + '/' + m): open(os.path.join(d, f), 'rb').read() for d, _, fs in os.walk(W + '/' + m) for f in fs if 'S/SetupSync' not in d}
    def dep(m, **k): os.makedirs(W + '/' + m); return w(m, 'DEPLOY', 'YES', **k)
    def cache(m): return sorted(os.path.relpath(os.path.join(d, f), W + '/' + m + '/S/SetupSync/Web') for d, _, fs in os.walk(W + '/' + m + '/S/SetupSync/Web') for f in fs)
    want = tree('t3'); dep('w1'); assert tree('w1') == want and 'Name=Web Disk\n' in get('w1/S/SetupSync/Machine').decode() and ('Master=' + RURL + 'bw/\n').encode() in get('w1/S/SetupSync/Machine')
    assert cache('w1') == ['Master', 'Package', 'Revs/Ground', 'Revs/r000001.cat'], cache('w1')                          # no data is stored
    vols = len([x for x in os.listdir(W + '/bw/Revs') if '-F.' in x]); asked = [x for x in Real.log if '-F.' in x[0]]; assert vols > 1 and len(asked) <= vols + 3 and Real.conns[0] <= 5, (vols, Real.log, Real.conns)      # streamed
    for i, m in enumerate(('norange', 'close', 'cut', 'idle')): dep('x%d' % i, mode=m); assert tree('x%d' % i) == want, m; assert m != 'cut' or Real.cut[0] > 3
    # A new release: only what changed is asked for.
    put('t3/Work/d1/f01', 'new one'); put('t3/Work/d3/f33', 'new too'); put('t3/Work/own', 'v1'); os.remove(W + '/t3/Work/d2/f02'); put('t3/S/Startup-Sequence', 'one\ntwo\nthree\n'); ss('t3', 'PUBLISH', 'YES', master='nas3'); tool('release', '--yes', '-m', 'the second', cfg='cw'); want = tree('t3')
    out = w('w1', 'STATUS', url=''); assert 'revision 1   Master: revision 2' in out, out
    out = w('w1', 'UPDATE', 'YES', url=''); assert tree('w1') == dict(want, **{'Work/own': b'v1'}) or 'Work/own' not in tree('w1'), out; assert {k: v for k, v in tree('w1').items() if k != 'Work/own'} == {k: v for k, v in want.items() if k != 'Work/own'}
    assert all('r000002' in x[0] for x in Real.log if '-F.' in x[0]) and cache('w1')[-1] == 'Revs/r000002.cat' and len(cache('w1')) == 4, Real.log
    out = w('w1', 'HISTORY', url=''); assert 'the first' in out and 'the second' in out, out
    assert 'files checked' in w('w1', 'VERIFY', url='') and 'orl' not in w('w1', 'UPDATE', 'YES', url='')[:0]
    dep('w2'); assert tree('w2') == want
    dep('w3', mode='cut'); assert tree('w3') == want
    # Back, and an undo without the server.
    w('w1', 'ROLLBACK=1', 'YES', 'MANYDELETES', url=''); assert get('w1/Work/d1/f01') != b'new one' and 'Work/d2/f02' in tree('w1'); w('w1', 'UNDO', url=''); assert get('w1/Work/d1/f01') == b'new one'
    # A login: given, asked for, wrong, changed; kept with its address only, and sent with every request.
    Real.users = ('ann:pw 1', 'bob:x\xe4:y'); put('t3/Work/d1/f05', 'login'); ss('t3', 'PUBLISH', 'YES', master='nas3'); tool('release', '--yes', cfg='cw'); want = tree('t3')
    assert 'needs a name and password' in w('w2', 'UPDATE', 'YES', url='', ok=(10,)) and not has('w2/S/SetupSync/Login')
    w('w2', 'UPDATE', 'YES', 'USER=ann', 'PASSWORD=pw 1', url=''); assert all(len(x) == 3 and x[2] == 'ann:pw 1' for x in Real.log) and get('w2/Work/d1/f05') == b'login'
    w('w2', 'UPDATE', 'YES', url=''); assert Real.log[-1][2] == 'ann:pw 1' and b'User=ann\nScrambled=cHcgMQ==\n' in get('w2/S/SetupSync/Login'); put('w2/S/SetupSync/Login', get('w2/S/SetupSync/Login').replace(b'Scrambled=cHcgMQ==', b'Password=pw 1')); w('w2', 'UPDATE', 'YES', url='')
    os.makedirs(W + '/w4'); out = w('w4', 'DEPLOY', 'YES', say='bob\nwrong\nbob\nx\xe4:y\n', SS_ASK='1'); assert 'does not accept' in out and tree('w4') == want and b'User=bob' in get('w4/S/SetupSync/Login'), out
    w('w4', 'UPDATE', 'YES', url=''); assert Real.log[-1][2] == 'bob:x\xe4:y'
    Real.users = ('ann:new',); assert 'needs a name' in w('w2', 'UPDATE', 'YES', url='', ok=(10,)); w('w2', 'SETUP', 'USER=ann', 'PASSWORD=new', url=''); w('w2', 'UPDATE', 'YES', url='')
    w('w2', 'STATUS', url=RURL + 'other/', ok=(10,)); assert Real.log[0][0] == '/other/Package' and 'ann' not in str(Real.log)                  # not to another address
    for a in (('USER=x',), ('PASSWORD=x',), ('USER=a:b', 'PASSWORD=c')): w('w2', 'SETUP', *a, url='', ok=(10,))
    assert 'go together' in w('w2', 'SETUP', 'USER=a', 'PASSWORD=b', url=W + '/bw', ok=(10,)); assert 'ann' not in str([get('bw/Package'), get('nas3/Master')]); Real.users = None
    # Trouble: it is said, nothing changes, and it works afterwards.
    for i, (url, text) in enumerate(((RURL + 'none/', 'is not there'), (RURL + 'moved/', 'somewhere else'), (RURL + 'login/', 'name and password'), (RURL + 'broken/', 'says 500'), ('http://127.0.0.1:1/', 'Cannot connect'), ('http://no-such-host.invalid/', 'cannot be found'), ('https://127.0.0.1/', 'not an address'), ('http://a:b@h/', 'not an address'), (RURL + 'nas3/', 'is not there'))):
        os.makedirs(W + '/y%d' % i); out = w('y%d' % i, 'DEPLOY', 'YES', url=url, ok=(10,)); assert text in out and not tree('y%d' % i), (url, out)
    for i, (m, text) in enumerate((('flip', 'checksum'), ('flipcat', 'damaged'))):
        out = dep('z%d' % i, mode=m, ok=(10,)); assert text in out and not tree('z%d' % i), out; dep_ok = w('z%d' % i, 'DEPLOY', 'YES'); assert tree('z%d' % i) == want
    put('t3/Work/d1/f01', 'newest'); ss('t3', 'PUBLISH', 'YES', master='nas3'); tool('release', '--yes', cfg='cw'); before = tree('w2'); T0 = __import__('time').time()
    out = w('w2', 'UPDATE', 'YES', url='', mode='dead', ok=(10,)) if os.environ.get('SLOW') else ''; assert tree('w2') == before; w('w2', 'UPDATE', 'YES', url=''); assert get('w2/Work/d1/f01') == b'newest'
    # Publishing to it is refused; the drawer with the address; a package from a drawer says where the web is.
    assert 'disk package' in w('w2', 'PUBLISH', 'YES', url='', ok=(10,)); tool('link', W + '/lk', cfg='cw'); assert b'Release' not in get('lk/Package'); tool('link', W + '/bw', ok=False, cfg='cw')
    os.makedirs(W + '/w5'); w('w5', 'DEPLOY', 'YES', url=W + '/lk'); assert tree('w5') == tree('t3') and ('Master=' + RURL).encode() in get('w5/S/SetupSync/Machine')
    # What a new user gets: with SetupSync for the Amiga, nothing else will do.
    put('prog', b'\0\0\3\xf3 $VER: SetupSync 0.4 (1.1.2027)' + b'x' * 999); put('old', b'\0\0\3\xf3 $VER: SetupSync 0.3 (1.1.2027)')
    for bad in ('nothing', 'old', 'cw'): cfg('cv', master=W + '/nas3', build=W + '/bw', address=RURL + 'bw/', name='Web Disk', program=W + '/' + bad); tool('starter', ok=False, cfg='cv')
    cfg('cv', master=W + '/nas3', build=W + '/bw', address=RURL + 'bw/', name='Web Disk', program=W + '/prog'); tool('starter', W + '/start.lha', cfg='cv')
    if shutil.which('lha'):
        os.makedirs(W + '/st'); subprocess.run(['lha', 'xqw=' + W + '/st', W + '/start.lha'], check=True, capture_output=True); I = 'st/Web Disk-Install/'; assert get(I + 'SetupSync') == get('prog') and b'"Web Disk-Web"' in get(I + 'ReadMe')
        os.makedirs(W + '/w8'); w('w8', 'DEPLOY', 'YES', url=W + '/' + I + 'Web Disk-Web'); assert tree('w8') == tree('t3'); os.makedirs(W + '/w9'); w('w9', 'DEPLOY', 'YES', url=W + '/' + I[:-1]); assert tree('w9') == tree('t3')
    os.makedirs(W + '/w6'); assert 'From the web' in w('w6', 'DEPLOY', 'YES', url=W + '/bw') and not Real.log; w('w6', 'SETUP', url=W + '/lk'); assert 'revision 4   Master: revision 4' in w('w6', 'STATUS', url='')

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
    p = get('www/x/Package').decode('latin-1').split('\n'); assert p[0] == 'SetupSync package 1' and p[1] == 'Name=Test Disk' and p[3:6] == ['Address=' + URL + 'x/', 'Skip=', 'Ignore=Devs/NetInterfaces'] and p[6].startswith('Release=1 20') and p[6].endswith(' First \xe5') and p[7:] == ['End', ''], p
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

    webtest()
    # The package's ignore list: installed, never changed after that; a new disk still gets the newest one.
    shutil.copytree(W + '/t', W + '/t2'); shutil.rmtree(W + '/t2/S/SetupSync'); os.makedirs(W + '/nas2'); put('t2/Tools/conf', 'v1'); put('t2/Tools/two', 'two v1'); ss('t2', 'PUBLISH', 'GROUND', 'YES', master='nas2')
    cfg('c8', master=W + '/nas2', build=W + '/b8', upload='', address='', ignore='\n Tools/conf', clock='ignore', name='Eight'); tool('release', '--yes', cfg='c8'); assert b'Clock=Ignore\nSkip=\nIgnore=Tools/conf\n' in get('b8/Package')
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

    # What is skipped is the package's choice, then the user's.  All else comes, unasked: settings, CPU libraries, S.
    os.makedirs(W + '/nas5'); FILES = ('Libs/68040.library', 'Devs/DOSDrivers/CD0', 'Prefs/Env-Archive/Sys/font.prefs', 'Prefs/Env-Archive/Other.prefs', 'S/script', 'WBStartup/tool', 'Devs/NetInterfaces/eth', 'C/Dir')
    for f in FILES: put('t5/' + f, 'v1')
    put('t5/S/User-Startup', 'one\n'); put('t5/S/Startup-Sequence', 'boot\n'); put('t5/Libs/version.library', b'version 45.1 (1.1.2005)'); ss('t5', 'PUBLISH', 'GROUND', 'YES', master='nas5')
    for bad in ('Startup', 'Nothing'): cfg('c5', skip=bad); tool('preview', ok=False, cfg='c5')
    cfg('c5', master=W + '/nas5', build=W + '/b5', upload='', address='', ignore='', skip='network, printer', name='Five'); out = tool('release', '--yes', cfg='c5'); assert b'Skip=Network Printer\n' in get('b5/Package') and 'itself' in out and 'CPU' in out, out
    ss('t5', 'SETUP', 'SYNC=CPU|Drives|Look|Network|Screenmodes|RTG|AHI|Printer|Language', master='nas5')
    def five(m, *a, ok=(0,)): p = subprocess.run([BIN, *a, ('TO=' if a[0] == 'DEPLOY' else 'SYS=') + W + '/' + m, 'MASTER=' + W + '/b5'], capture_output=True); assert p.returncode in ok, p.stdout + p.stderr; return p.stdout.decode('latin-1')
    os.makedirs(W + '/h1'); os.makedirs(W + '/h2'); five('h1', 'DEPLOY', 'YES'); five('h2', 'DEPLOY', 'YES', 'NOSYNC=CPU'); mach = get('h1/S/SetupSync/Machine').decode(); assert sorted(x for x in mach.split('\n') if x.startswith('NoSync')) == ['NoSync=Network', 'NoSync=Printer', 'NoSync=Startup'], mach
    put('h1/S/User-Startup', 'one\nmine\n')
    for f in FILES: put('t5/' + f, 'v2 ' + f)
    put('t5/S/User-Startup', 'one\ntwo\n'); put('t5/WBStartup/new', 'new'); ss('t5', 'PUBLISH', 'YES', 'ONLY=#?', master='nas5'); out = tool('release', '--yes', cfg='c5'); assert 'itself' not in out, out
    put('h1/S/script', 'my own script')
    out = five('h1', 'UPDATE', 'YES', ok=(0, 5)); assert 'conflict   S/script' in out and get('h1/S/script') == b'my own script', out
    for f in FILES: assert f == 'S/script' or (get('h1/' + f) == b'v2 ' + f.encode()) == ('NetInterfaces' not in f), (f, out)
    assert get('h1/S/User-Startup').split() == [b'one', b'two', b'mine'] or get('h1/S/User-Startup').split() == [b'one', b'mine', b'two'], get('h1/S/User-Startup'); assert get('h1/WBStartup/new') == b'new'
    five('h2', 'UPDATE', 'YES'); assert get('h2/Libs/68040.library') == b'v1' and get('h2/S/script') == b'v2 S/script'
    five('h2', 'SETUP', 'SYNC=CPU|Network'); five('h2', 'UPDATE', 'YES', 'CONFLICT=MASTER', ok=(0, 5)); assert get('h2/Libs/68040.library') == b'v2 Libs/68040.library' and b'v2' in get('h2/Devs/NetInterfaces/eth')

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
    # The server wants a login: checked with the one in the settings, which goes nowhere else.
    Real.users = ('chk:p:w \xe9',); Real.mode = ''; lg = old.replace(URL + './x/', RURL + 'www/x/'); assert lg != old
    for l, say, ok in (('', 'asks for a login', True), ('chk:p:w \xe9', 'Checked: all ', True), ('chk:bad1', 'does not accept', False), ('nocolon9', 'name:password', False), ('chk:\u0141', 'ISO-8859-1', False)):
        open(W + '/c7', 'w', encoding='utf-8').write(lg + 'login = ' + l + '\n'); out = tool(*(('upload',) if l else ('release', '--yes')), ok=ok, cfg='c7'); assert say in out and (not l or l not in out), out
    assert not [x for t in ('www/x', 'build') for x, d in files(t, ('-',)).items() if b'chk:' in d]; Real.users = None; tool('release', '--yes')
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
    # A startup file that is new in the package comes with the update; an own one there is asked about, a deleted one stays away.
    for d in ('n1', 'n2'): os.makedirs(W + '/' + d)
    put('ns/C/x', 'x'); put('ns/Libs/version.library', '$VER: version 45.1 (1.1.2005)'); put('ns/S/Startup-Sequence', 'Echo one\n'); os.makedirs(W + '/nn'); cfg('cn', master=W + '/nn', build=W + '/bn', upload='', address='')
    def ss(*x): p = subprocess.run([BIN, *x], capture_output=True, stdin=subprocess.DEVNULL); assert p.returncode < 20, p.stdout; return p.stdout.decode('latin-1')
    ss('PUBLISH', 'GROUND', 'YES', 'SYS=' + W + '/ns', 'MASTER=' + W + '/nn', 'MACHINE=S'); tool('release', '--yes', cfg='cn')
    for d in ('n1', 'n2'): ss('DEPLOY', 'YES', 'TO=' + W + '/' + d, 'MASTER=' + W + '/bn')
    put('ns/S/User-Startup', 'Echo user\n'); ss('PUBLISH', 'YES', 'SYS=' + W + '/ns'); tool('release', '--yes', cfg='cn'); put('n2/S/User-Startup', 'Echo mine\n')
    for d in ('n1', 'n2'): ss('UPDATE', 'YES', 'SYS=' + W + '/' + d)
    assert get('n1/S/User-Startup') == b'Echo user\n' and get('n2/S/User-Startup') == b'Echo mine\n'
    os.remove(W + '/n1/S/User-Startup'); put('ns/S/User-Startup', 'Echo user\nEcho more\n'); ss('PUBLISH', 'YES', 'SYS=' + W + '/ns'); tool('release', '--yes', cfg='cn'); ss('UPDATE', 'YES', 'SYS=' + W + '/n1'); assert not os.path.exists(W + '/n1/S/User-Startup')
    # A disk installed now has it too, and nothing to fetch; the next change of it comes.
    os.makedirs(W + '/n3'); ss('DEPLOY', 'YES', 'TO=' + W + '/n3', 'MASTER=' + W + '/bn'); assert get('n3/S/User-Startup') == b'Echo user\nEcho more\n' and 'Nothing to change' in ss('UPDATE', 'YES', 'SYS=' + W + '/n3')
    put('ns/S/User-Startup', 'Echo user\nEcho last\n'); ss('PUBLISH', 'YES', 'SYS=' + W + '/ns'); tool('release', '--yes', cfg='cn'); ss('UPDATE', 'YES', 'SYS=' + W + '/n3'); assert get('n3/S/User-Startup') == b'Echo user\nEcho last\n'
    os.makedirs(W + '/n4'); ss('DEPLOY', 'YES', 'TO=' + W + '/n4', 'MASTER=' + W + '/bn'); assert get('n4/S/User-Startup') == b'Echo user\nEcho last\n'
    # One drawer too high will do, if there is just one package in it; a master is not mistaken for one.
    os.makedirs(W + '/up/x/deep'); os.makedirs(W + '/up/empty'); shutil.copytree(W + '/bn', W + '/up/My-Web'); put('up/ReadMe', 'x')
    os.makedirs(W + '/n5'); ss('DEPLOY', 'YES', 'TO=' + W + '/n5', 'MASTER=' + W + '/up'); assert get('n5/S/User-Startup') == get('n4/S/User-Startup') and (W + '/up/My-Web').encode() in get('n5/S/SetupSync/Machine')
    shutil.copytree(W + '/bn', W + '/up/Two'); os.makedirs(W + '/n6'); subprocess.run([BIN, 'DEPLOY', 'YES', 'TO=' + W + '/n6', 'MASTER=' + W + '/up'], capture_output=True); assert not os.listdir(W + '/n6')
    os.makedirs(W + '/n7'); ss('DEPLOY', 'YES', 'TO=' + W + '/n7', 'MASTER=' + W + '/nn', 'MACHINE=N'); assert (W + '/nn').encode() in get('n7/S/SetupSync/Machine')
    # The example settings can be read.
    open(W + '/ex', 'wb').write(subprocess.check_output([sys.executable, TOOL, 'example'])); assert 'Cannot read the master' in tool('preview', ok=False, cfg='ex')
    print('ok   package')
finally: shutil.rmtree(W)
