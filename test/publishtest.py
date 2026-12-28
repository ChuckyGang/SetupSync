#!/usr/bin/env python3
"""Web-Distribution/publish.py. With "window" also the window itself (needs a display); PUBLISH= tests another copy."""
import os, shutil, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); DIR = os.path.abspath(os.environ.get('PUBLISH') or HERE + '/../Web-Distribution')
W = tempfile.mkdtemp(prefix='sspub-'); os.environ.update(HOME=W + '/home', XDG_CONFIG_HOME=W + '/home/.config'); os.makedirs(W + '/home/Desktop')
sys.dont_write_bytecode = True; sys.path.insert(0, DIR)
import package, publish
BIN = os.path.join(HERE, '..', 'host', 'setupsync')
def put(p, d): p = W + '/' + p; os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(d)
def ss(*a): p = subprocess.run([BIN, *a], capture_output=True, stdin=subprocess.DEVNULL); assert p.returncode == 0, p.stdout
try:
    # Settings: what is not touched stays, a second time changes nothing.
    V = dict(name='Test Disk', master=W + '/nas', build=W + '/build', address='', upload=W + '/www', exclude=['Secret', '#?.key'], ignore=[], skip='Network CPU')
    t = publish.change(package.EXAMPLE, V); assert publish.change(t, V) == t
    P = W + "/a b%$'c.cfg"; c = publish.save(P, t); assert c.name == 'Test Disk' and c.skip == ['Network', 'CPU'] and c.excluded('S/x.key') and c.excluded('Secret') and not c.excluded('C/x') and c.split == 8 and os.stat(P).st_mode & 0o777 == 0o600
    assert t.count('# ') >= package.EXAMPLE.count('# ') - 8 and all(l in t for l in package.EXAMPLE.splitlines() if l.startswith('# '))
    t2 = publish.change(t, dict(exclude=['C/One'], ignore=['A', 'B'])); c = publish.save(P, t2); assert not c.excluded('Secret') and c.excluded('C/One') and c.ignore == ['A', 'B']
    try: publish.save(P, publish.change(t, dict(name='a/b'))); assert 0
    except package.Stop as e: assert '.new' not in str(e)
    assert open(P).read() == t2 and not os.path.exists(P + '.new'); publish.save(P, t)
    # The example for Apache is the same in both places.
    conf = [l.strip() for l in open(DIR + '/apache-example.conf') if l.strip() and l[0] != '#']; how = [l.strip() for l in open(DIR + '/HOWTO.txt') if l.strip()]; i = how.index(conf[0]); assert how[i:i + len(conf)] == conf
    # The icon starts the right thing, also with odd characters in the path.
    d = publish.shortcut(P); assert d == W + '/home/Desktop/Publish Test Disk.desktop' and os.access(d, os.X_OK)
    e = [l[5:] for l in open(d).read().splitlines() if l.startswith('Exec=')][0].replace('\\\\', '\\').replace('%%', '%'); assert subprocess.check_output(['sh', '-c', "printf '%s\\n' " + e], text=True).splitlines() == ['python3', DIR + '/publish.py', P], e
    if 'window' in sys.argv:
        put('src/C/x', b'x'); put('src/Libs/version.library', b'$VER: version 45.1 (1.1.2005)'); os.makedirs(W + '/nas'); ss('PUBLISH', 'GROUND', 'YES', 'SYS=' + W + '/src', 'MASTER=' + W + '/nas', 'MACHINE=S')
        publish.windows(); said = []; answer = [True]
        class Box: showerror = showinfo = staticmethod(lambda t, m, **k: said.append(m)); askyesno = staticmethod(lambda t, m, **k: (said.append(m), answer[0])[1])
        class Files: asksaveasfilename = staticmethod(lambda **k: answer[0])
        publish.messagebox, publish.filedialog = Box, Files
        a = publish.App(P)
        def wait(first=.2):
            end = time.time() + first
            while time.time() < end or a.job: a.root.update(); time.sleep(.01); assert time.time() < end + 30
        def on(b): return not b.instate(['disabled'])
        def shot(n):
            if os.environ.get('SHOTS'): a.root.update(); subprocess.run(['xwd', '-silent', '-id', a.root.wm_frame(), '-out', os.environ['SHOTS'] + '/%s.xwd' % n])
        wait(); assert a.go_b['text'] == 'Publish release 1' and on(a.go_b) and 'no release yet' in a.state['text'], a.text; shot('first')
        answer[0] = False; a.publish(); wait(); assert not os.path.exists(W + '/build')                    # said no
        answer[0] = True; a.comment.set('Räksmörgås'); a.publish(); assert not on(a.go_b); wait(); assert 'Release 1 is the newest' in a.state['text'] and not on(a.go_b), a.text
        assert os.path.exists(W + '/www/Package') and package.Package(W + '/build').revs[0][3] == 'Räksmörgås'
        a.look(); wait(); assert 'Nothing is new' in a.state['text'] and not on(a.go_b)
        # The revision that was shown is released, not a newer one; its comment is suggested.
        put('src/C/two', b'2'); ss('PUBLISH', 'YES', 'COMMENT=second', 'SYS=' + W + '/src'); a.look(); wait(); assert a.comment.get() == 'second' and on(a.go_b) and 'C/two' in a.text; shot('second')
        put('src/C/three', b'3'); ss('PUBLISH', 'YES', 'SYS=' + W + '/src'); a.publish(); wait(); assert package.Package(W + '/build').last == 2 and 'C/three' not in a.text, a.text
        a.look(); wait(); assert 'C/three' in a.text and a.go_b['text'] == 'Publish release 3'
        # An upload that fails, and again.
        shutil.move(W + '/www', W + '/w'); open(W + '/www', 'w').close(); a.publish(); wait(); assert 'did not work' in a.state['text'] and 'ERROR' in a.text, a.text
        os.remove(W + '/www'); shutil.move(W + '/w', W + '/www'); a.run('upload'); wait(); assert 'release 3 is the newest' in a.text
        for x in ('check', 'list'): a.run(x); wait(); assert 'ERROR' not in a.text
        for part in (None, 'THE WEB SERVER'):
            a.help(part); w = [x for x in a.root.winfo_children() if x.winfo_class() == 'Toplevel'][0]; w.update(); t = [x for x in w.winfo_children() if x.winfo_class() == 'Text'][0]
            assert (t.get('@0,0 linestart', '@0,0 lineend') == part) if part else 'STEP BY STEP' in t.get('1.0', '2.0'), t.get('@0,0 linestart', '@0,0 lineend'); assert t.tag_ranges('head')
            if os.environ.get('SHOTS'): time.sleep(.3); w.update(); subprocess.run(['xwd', '-silent', '-id', w.wm_frame(), '-out', os.environ['SHOTS'] + '/help%d.xwd' % bool(part)])
            w.destroy()
        # Settings, with an error first; then an archive.
        a.settings(); f = [x for x in a.root.winfo_children() if x.winfo_class() == 'Toplevel']; assert f; f[0].destroy()
        f = publish.Form(a, P); f.v['address'].set('https://x/'); f.save(); assert 'address must be' in said[-1]
        f.v['address'].set('http://x.org/disks/'); f.v['upload'].set('/srv/disks'); f.secret(); f.secret(); n = f.v['address'].get(); assert len(n) == 52 and n.startswith('http://x.org/disks/') and f.v['upload'].get() == '/srv/disks/' + n[19:-1]
        if os.environ.get('SHOTS'): f.w.update(); time.sleep(.3); f.w.update(); subprocess.run(['xwd', '-silent', '-id', f.w.wm_frame(), '-out', os.environ['SHOTS'] + '/form.xwd'])
        f.v['upload'].set(W + '/www'); answer[0] = False; f.save(); assert 'same name' in said[-1] and 'Network CPU' in open(P).read() and 'x.org' not in open(P).read(); answer[0] = True; f.skip['AHI'].set(True); f.save(); wait(); assert a.cfg.skip == ['AHI', 'Network', 'CPU'] and 'Only the settings' in a.state['text'] and on(a.go_b), a.state['text']
        if os.path.exists(DIR + '/SetupSync'): answer[0] = W + '/n.lha'; a.starter(); wait(); assert os.path.exists(W + '/n.lha'), a.text
        answer[0] = W + '/new.cfg'; a.new(); f = [x for x in a.root.winfo_children() if x.winfo_class() == 'Toplevel']; assert len(f) == 1; f[0].destroy()
        a.quit(); assert open(publish.LAST).read().strip() == P
    print('ok   publish')
finally: shutil.rmtree(W)
