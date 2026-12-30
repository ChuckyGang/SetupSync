#!/usr/bin/env python3
"""The window, driven by scripts without a display (host/setupsync-gui), and
what it did checked with the command line tests' own reader.
SHOTS=<directory> keeps screenshots."""
import os, sys, shutil, subprocess, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import ssformat
GUI, CLI = HERE + '/../host/setupsync-gui', HERE + '/../host/setupsync'
CHECK, PUBLISH, UPDATE, ROLL, SETTINGS, DIFF, NEW, STARTER, MASTER, SYSTEM, HISTORY, ABOUT, PACKAGE, STOP = range(1, 15)
OPEN, ALL, NONE, CANCEL, DONE, PATH, BOTH, NEVER, COMMENT = range(402, 411)
LEFT, RIGHT, UP, DOWN, SPACE = 257, 258, 261, 262, 32
shots = os.environ.get('SHOTS'); W = tempfile.mkdtemp(prefix='ssg-', dir='/tmp'); N = [0]

def put(p, d, t=1700000000):
    os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(d if isinstance(d, bytes) else d.encode()); os.utime(p, (t, t))
def get(p): return open(p, 'rb').read().decode() if os.path.exists(p) else None
def gad(i): return ['gadid %d' % i]
def key(k, n=1): return ['key %d' % k] * n
def shot(n): return ['shot %s/%s.ppm' % (shots, n)] if shots else []
def gui(m, *steps, size='640x480', ok=0):
    s = W + '/script'; lines = [x for st in steps for x in (st if isinstance(st, list) else [st])]
    open(s, 'w').write('\n'.join(lines + ['dump', 'quit', '']))
    p = subprocess.run([GUI, 'SYS=' + m], capture_output=True, timeout=60, env=dict(os.environ, AMIBACKUP_GUI_HEADLESS='1',
                       AMIBACKUP_GUI_SCRIPT=s, AMIBACKUP_GUI_SIZE=size, AMIBACKUP_ROOTS=';'.join([W + '/a', W + '/b', W + '/c', W + '/nas'])))
    out = p.stdout.decode('latin-1') + p.stderr.decode('latin-1')
    assert p.returncode == ok, (lines, p.returncode, out[-3500:]); return out
def undo(m, *a): out = cli('UNDO', 'SYS=' + m, *a); assert 'taken back' in out, out
def cli(*a): return subprocess.run([CLI, *a], capture_output=True).stdout.decode('latin-1')
def cat(n): return {r['path']: r for r in ssformat.catalog(W + '/nas/os/Revs/r%06d.cat' % n)[1]}

a, b, c = W + '/a', W + '/b', W + '/c'; os.makedirs(W + '/nas'); os.makedirs(c)
for m in (a, b):
    put(m + '/Libs/version.library', b'version 45.1 (1.1.2005)'); put(m + '/C/Dir', 'dir'); put(m + '/C/List', 'list'); put(m + '/Tools/Old/x', 'x')
put(a + '/S/Startup-Sequence', 'boot'); put(a + '/S/Mine', 'mine'); put(a + '/WBStartup/Clock', 'clock'); put(a + '/Private/diary', 'secret'); put(a + '/Devs/Monitors/PAL', 'pal')
put(a + '/T/junk', 'junk')

# no settings yet: that window is there by itself; without a master only Settings and About can be pressed
def grey(out): return {int(l.split('id=')[1].split()[0]) for l in out.split('\n') if 'gad id=' in l and 'BUTTON' in l.upper() and l.endswith('DISABLED')}
out = gui(a, shot('first'), 'expect This machine', gad(208), shot('main_first'), 'expect Press Settings'); assert grey(out) == set(range(1, 15)) - {SETTINGS, ABOUT, PACKAGE}, out
gui(a, gad(208), gad(SETTINGS), 'expect This machine', gad(208), gad(PUBLISH), gad(SYSTEM), 'expect Press Settings')

# the clock is in sight; one that is not set is told at the start and before something is written
os.environ['AMIBACKUP_NOW'] = '1978-01-01 00:07'
out = gui(a, 'expect The clock of this Amiga is not set', shot('clock'), 'gad OK', 'expect This machine', gad(208), shot('clock_main')); assert 'Clock: 1978-01-01 00:07 WRONG' in out, out
os.environ['AMIBACKUP_NOW'] = '2027-03-04 05:06'; out = gui(a, 'expect This machine', gad(208)); assert 'Clock: 2027-03-04 05:06"' in out, out
del os.environ['AMIBACKUP_NOW']

# settings: the master is made, the box "CPU" off, a drawer never touched
out = gui(a, shot('settings'), 'set 201 A', 'set 202 The first one', 'set 203 ' + W + '/nas/os', gad(224), gad(206),
          key(DOWN, 3), shot("never"), key(SPACE), gad(DONE), gad(207), 'expect There is no drawer', 'gad Make it', 'expect settings are saved', shot('main_saved'))
t = get(a + '/S/SetupSync/Machine')
assert 'Name=A\n' in t and 'Sync=CPU\n' in t and 'NoSync=Network\n' in t and 'Never=Private\n' in t, t
assert os.path.isdir(W + '/nas/os') and 'Machine: A - The first one' in out, out
# an empty master: only the ground install makes sense
assert grey(out) == set(range(1, 15)) - {SETTINGS, ABOUT, PACKAGE, STARTER} and 'The master is empty' in out, out
out = gui(a, shot('main_empty')); assert grey(out) == set(range(1, 15)) - {SETTINGS, ABOUT, PACKAGE, STARTER} and 'The master is empty' in out, out
os.rename(W + '/nas/os', W + '/nas/away'); out = gui(a); assert grey(out) == {STOP} and 'annot find' in out, out; os.rename(W + '/nas/away', W + '/nas/os')      # not there: nobody knows
print('ok   settings, buttons')

# a first revision without a ground install, as the Shell can make it: Startup files and "ask" files do not go by themselves
out = cli('PUBLISH', 'YES', 'SYS=' + a, 'SKIP=C/List', 'COMMENT=First try'); assert 'Published revision 1' in out, out
assert grey(gui(a)) == {STOP}; gui(a, gad(CHECK), 'expect DONE', shot('done'), 'gad OK')

os.environ['AMIBACKUP_NOW'] = '2025-12-31 23:59'
for b_ in (PUBLISH, UPDATE, ROLL, DIFF, NEW, STARTER, MASTER): gui(a, 'gad OK', gad(b_), 'expect is not set', 'gad Cancel', 'expect SetupSync V')
gui(a, 'gad OK', gad(CHECK), 'expect DONE'); gui(a, 'gad OK', gad(PUBLISH), 'gad Go on anyway', 'expect This is sent to the master', gad(CANCEL), 'expect Called off'); assert not os.path.exists(W + '/nas/os/Revs/r000002.cat')
del os.environ['AMIBACKUP_NOW']; print('ok   the clock')

r = cat(1)
assert 'C/Dir' in r and 'C/List' not in r and 'Tools/Old/x' in r and not [x for x in r if x[:3] in ('S/M', 'S/S', 'Pri', 'T/j', 'WBS') and '/' in x], sorted(r)
assert 'Comment=First try' in get(W + '/nas/os/Revs/r000001.txt')
gui(a, gad(PUBLISH), gad(CANCEL), 'expect Called off'); gui(a, gad(CHECK), 'expect 1 to publish, 0 to fetch, 2 settings')
gui(a, gad(PUBLISH), gad(NONE), gad(DONE), 'expect Nothing is ticked', 'gad Cancel', 'expect Called off'); assert not os.path.exists(W + '/nas/os/Revs/r000002.cat')
print('ok   publish, untick, cancel')

# the second machine: a conflict answered, a file never touched from the review
put(b + '/C/Dir', 'other dir', 1700000500); put(b + '/Only/here', 'b'); cli('SETUP', 'SYS=' + b, 'MACHINE=B', 'MASTER=' + W + '/nas/os')
put(a + '/C/List', 'list'); put(a + '/New/one', '1'); put(a + '/New/two', '2'); put(a + '/New/three', '3'); gui(a, gad(PUBLISH), gad(DONE), 'expect Published revision 2')
gui(b, gad(PUBLISH), 'expect Update first')
out = gui(b, gad(UPDATE), shot('update'), 'expect This comes from the master', key(DOWN, 4), key(SPACE), shot('both'), 'expect changed on this machine and on the master', 'gad Keep both',
          key(DOWN, 3), key(SPACE), key(DOWN), gad(NEVER), 'expect Never sync', 'gad Never touch it', shot('update_answered'), gad(DONE), 'gad Only this time', 'expect 1 old differences', 'gad Meant to be so', 'expect revision 2')
assert get(b + '/C/Dir') == 'dir' and get(b + '/C/Dir-mine') == 'other dir', os.listdir(b + '/C')
new = {x for x in ('one', 'two', 'three') if get(b + '/New/' + x)}; assert new == {'two'}, new
assert 'Never=New/three' in get(b + '/S/SetupSync/Machine')
gui(b, gad(CHECK), 'expect 3 to publish, 1 to fetch, 0 settings')
undo(b); assert get(b + '/C/Dir') == 'other dir' and not get(b + '/New/two') and get(b + '/Only/here') == 'b'
print('ok   update, both sides, never touch, undo')

# undo with a file changed since
gui(b, gad(UPDATE), gad(DONE), 'gad Cancel', 'expect Called off'); gui(b, gad(UPDATE), gad(DONE), 'gad Meant to be so', 'expect revision 2'); put(b + '/New/two', 'edited', 1700009000)
undo(b, 'FORCE'); assert get(b + '/New/two') is None
print('ok   undo of changed files')

# many deletions are asked about again
for i in range(60): put(a + '/Lots/%02d' % i, 'x')
gui(a, gad(PUBLISH), gad(DONE), 'expect Published'); shutil.rmtree(a + '/Lots')
gui(a, gad(PUBLISH), gad(DONE), 'expect CAREFUL', shot('careful'), 'gad Back to the list', gad(CANCEL), 'expect Called off'); gui(a, gad(PUBLISH), gad(DONE), 'expect CAREFUL', 'gad Cancel', 'expect Called off')
gui(a, gad(PUBLISH), gad(DONE), 'gad Delete them', 'expect Published revision 4'); assert 'Lots/01' not in cat(4)
print('ok   many deletions')

# unticked for good: a new drawer is one line, a file in an old drawer its own; then "Both..." for the whole list
d, e, nas2 = W + '/d', W + '/e', W + '/nas/two'; os.makedirs(nas2)
for m in (d, e):
    for f in ('C/x', 'L/y', 'Tools/z'): put(m + '/' + f, m[-1])
    put(m + '/Libs/version.library', b'version 45.1 (1.1.2005)'); cli('SETUP', 'SYS=' + m, 'MACHINE=' + m[-1], 'MASTER=' + nas2)
for f in ('C/warp', 'Warp/1', 'Warp/In/2', 'Tools/good', 'Tools/x(1)'): put(d + '/' + f, 'w')
assert 'Published revision 1' in cli('PUBLISH', 'YES', 'SYS=' + d)
gui(e, gad(UPDATE), gad(NONE), gad(DONE), 'expect You unticked 7.', 'gad Cancel', 'expect Called off'); out = gui(e, gad(UPDATE), gad(NONE), gad(DONE), 'expect You unticked 7.', 'gad Back to the list', gad(DONE), 'gad Never again', 'expect 1 cannot be remembered', 'gad Go on', 'expect DONE')
t = get(e + '/S/SetupSync/Machine'); assert [l for l in t.split('\n') if l[:6] == 'Never='] == ['Never=C/warp', 'Never=Tools/good', 'Never=Warp'], t
assert not os.path.exists(e + '/Warp') and get(e + '/C/x') == 'e'
gui(e, gad(UPDATE), gad(BOTH), 'expect whole list', shot('both_scope'), 'gad Whole list', 'expect WHOLE LIST: 3 files', shot('both_all'), "gad Take the master's", gad(DONE), 'expect DONE')
assert [get(e + '/' + f) for f in ('C/x', 'L/y', 'Tools/z', 'Tools/x(1)', 'C/warp')] == ['d', 'd', 'd', 'w', None]
print('ok   unticked for good, both for the whole list')

# startup files, line by line
f, g, nas3 = W + '/f', W + '/g', W + '/nas/three'; os.makedirs(nas3); us = '; User-Startup\nAssign One: SYS:One\nPath SYS:One ADD\n'; US = '/S/User-Startup'
for m in (f, g):
    put(m + US, us + ('Assign Mine: Work:\n' if m == g else 'Assign Old: SYS:Old\n')); put(m + '/Libs/version.library', b'version 45.1 (1.1.2005)'); cli('SETUP', 'SYS=' + m, 'MACHINE=' + m[-1], 'MASTER=' + nas3)
assert 'Published revision 1' in cli('PUBLISH', 'YES', 'SYS=' + f)
gui(g, gad(UPDATE), shot('lines_old'), gad(DONE), 'expect 1 old differences', shot('lines_ask'), 'gad Meant to be so', 'expect revision 1')
assert get(g + US) == us + 'Assign Mine: Work:\n'
put(f + US, us.replace('One\nPath', 'One\n;BEGIN New\nAssign New: SYS:New\n;END New\nPath') + 'Assign Old: SYS:Old\nTool >NIL:\n', 1700005000)
gui(f, gad(CHECK), 'expect 2 to publish, 0 to fetch, 0 settings'); gui(f, gad(PUBLISH), gad(DONE), 'expect Published revision 2')
gui(g, gad(UPDATE), gad(OPEN), shot('lines_update'), key(DOWN, 6), key(SPACE), gad(DONE), 'expect You unticked 1.', shot('lines_un'), 'gad Never again', 'expect DONE')
assert get(g + US) == us.replace('One\nPath', 'One\n;BEGIN New\nAssign New: SYS:New\n;END New\nPath') + 'Assign Mine: Work:\n', get(g + US)
gui(g, gad(UPDATE), 'expect Nothing to fetch'); assert 'Never' not in get(g + '/S/SetupSync/Machine')
undo(g); assert 'New' not in get(g + US)
# block lines from the list: when sending, and with nothing else to send
put(f + US, get(f + US) + 'Private one\nPrivate two\n', 1700006000)
gui(f, gad(PUBLISH), key(DOWN, 2), gad(NEVER), 'expect Block these lines', shot('lines_block'), 'gad Block these lines', shot('lines_blocked'), gad(DONE), 'expect blocked with ;NOSYNC')
assert get(f + US).endswith('Tool >NIL:\n;NOSYNC\nPrivate one\nPrivate two\n;ENDNOSYNC\n'), get(f + US)
gui(f, gad(CHECK), 'expect 0 to publish, 0 to fetch, 0 settings'); put(f + US, get(f + US).replace('Private two', 'Private three'), 1700007000); gui(f, gad(CHECK), 'expect 0 to publish')
undo(f, 'FORCE'); assert ';NOSYNC' not in get(f + US) and 'Private two' in get(f + US)
print('ok   startup files, line by line')

# the ground install: a new master with all files, and a new machine from it
old = set(os.listdir(W + '/nas/os/Revs'))
gui(a, gad(STARTER), 'expect new machines start', 'gad Cancel'); gui(a, gad(STARTER), 'gad Go on', shot('ground_ask'), 'expect STARTS OVER', 'gad Cancel'); assert set(os.listdir(W + '/nas/os/Revs')) == old
gui(a, gad(STARTER), 'gad Go on', 'gad Start over', shot('starter'), gad(CANCEL), 'expect Called off'); assert set(os.listdir(W + '/nas/os/Revs')) == old
gui(a, gad(STARTER), 'gad Go on', 'gad Start over', gad(DONE), 'expect The ground install is on the master', shot('ground_done')); r = cat(1)
o = [x for x in os.listdir(W + '/nas/os') if x[:4] == 'Old-']; assert len(o) == 1 and set(os.listdir(W + '/nas/os/' + o[0])) == old and not os.path.exists(W + '/nas/os/Revs.old')
assert r['S/Startup-Sequence']['flags'] == r['S/Mine']['flags'] == r['Devs/Monitors/PAL']['flags'] == r['Private/diary']['flags'] == 2 and r['C/Dir']['flags'] == 0
gui(a, gad(CHECK), 'expect 0 to publish, 0 to fetch, 0 settings', 'expect about, 0 changed')
gui(a, gad(NEW), 'set 200 ' + b, 'set 201 X', gad(207), 'expect is not empty')
gui(a, gad(NEW), 'set 200 ' + c, 'set 201 C', gad(207), gad(CANCEL), 'expect Called off'); assert os.listdir(c) == ['S'] and os.listdir(c + '/S') == ['SetupSync']
put(a + '/Later/x', 'later'); us = get(a + '/S/Startup-Sequence'); put(a + '/S/Startup-Sequence', us.rstrip('\n') + '\nAssign Later: SYS:Later\n', 1700050000); gui(a, gad(PUBLISH), gad(DONE), 'expect Published revision 2')
d = W + '/dd'; os.makedirs(d)
gui(a, gad(NEW), 'set 200 ' + d, 'set 201 D', gad(207), shot('catchup'), 'expect Catch up all', 'gad Catch up all', gad(DONE), 'expect is ready', shot('caught_up'))
assert get(d + '/Later/x') == 'later' and get(d + '/S/Startup-Sequence') == get(a + '/S/Startup-Sequence') and get(d + '/Private/diary') == 'secret'; gui(d, gad(CHECK), 'expect 0 to publish, 0 to fetch, 0 settings', 'expect about, 0 changed')
# the picker: the line that is marked when it opens is in the field, OK takes it
out = gui(a, gad(NEW), gad(204), gad(DONE)); assert any('id=200' in l and W + '/a' in l for l in out.split('\n')), out
gui(a, gad(NEW), shot('new'), gad(209), shot('new_today'), gad(204), shot('pick'), key(DOWN, 2), gad(DONE), 'set 201 C', gad(207), 'gad Ground only', 'expect installed on the new', gad(DONE), 'expect is ready', shot('deployed'))
assert get(c + '/S/Startup-Sequence') == us and get(c + '/Tools/Old/x') == 'x' and not get(c + '/Later/x')
assert 'Dates=Today' in get(c + '/S/SetupSync/Machine') and 'Dates=Original' in get(d + '/S/SetupSync/Machine')
import time; assert os.stat(c + '/Tools/Old/x').st_mtime > time.time() - 3600 and os.stat(d + '/Tools/Old/x').st_mtime == 1700000000
gui(c, gad(CHECK), 'expect 0 to publish'); gui(c, gad(UPDATE), shot('c_update'), gad(DONE), 'expect at revision 2'); assert get(c + '/Later/x') == 'later' and get(c + '/S/Startup-Sequence') == get(a + '/S/Startup-Sequence')
gui(c, gad(CHECK), 'expect 0 to publish, 0 to fetch, 0 settings', 'expect about, 0 changed'); gui(c, gad(HISTORY), 'expect Ground install', shot('history'))
print('ok   ground install, new machine, catching up')

# what only this machine has: found, one line of the startup file and one file left out
gui(c, gad(DIFF), 'expect Nothing new')
put(c + '/Devs/Monitors/uaegfx', 'gfx'); put(c + '/P96/Prefs', 'prefs'); put(c + '/P96/In/x', 'x'); put(c + '/Tools/ForAll', 'all'); put(c + '/S/Startup-Sequence', get(c + '/S/Startup-Sequence') + 'P96Mode\nForAll >NIL:\n', 1700060000)
gui(c, gad(DIFF), shot('diff'), gad(CANCEL), 'expect Called off')
gui(c, gad(DIFF), gad(DONE), 'expect Shall this machine ignore', 'gad Cancel', 'expect Called off'); gui(c, gad(DIFF), key(DOWN, 4), key(SPACE), key(DOWN, 9), key(SPACE), shot('diff_un'), gad(DONE), 'expect Shall this machine ignore the 6', shot('diff_ask'), 'gad Back to the list', gad(DONE), 'gad Ignore them', 'expect This machine ignores', shot('diff_done'))
k = {r['path']: r['flags'] for r in ssformat.catalog(c + '/S/SetupSync/Kits/Ignore pack.cat')[1]}; assert k['P96'] == k['P96/In/x'] == k['Devs/Monitors/uaegfx'] == 0 and 'Tools/ForAll' not in k, k
assert get(c + '/S/Startup-Sequence').endswith(';NOSYNC\nP96Mode\n;ENDNOSYNC\nForAll >NIL:\n'), get(c + '/S/Startup-Sequence')
gui(c, gad(CHECK), 'expect 2 to publish, 0 to fetch, 0 settings'); gui(c, gad(PUBLISH), shot('diff_rest'), gad(DONE), 'expect Published revision 3')
gui(c, gad(DIFF), 'expect Nothing new'); assert not os.path.exists(W + '/nas/os/Kits')
gui(d, gad(UPDATE), gad(DONE), 'expect at revision 3'); assert not get(d + '/P96/Prefs') and get(d + '/Tools/ForAll')
gui(a, gad(UPDATE), gad(DONE), 'expect at revision 3'); assert not get(a + '/P96/Prefs') and get(a + '/Tools/ForAll')
put(d + '/Mine/x', 'x'); put(d + '/S/Startup-Sequence', get(d + '/S/Startup-Sequence') + 'Mine >NIL:\n', 1700070000)
gui(d, gad(DIFF), gad(DONE), 'gad Ignore them', 'expect ignores 2 more', shot('ignored'))
assert get(d + '/S/Startup-Sequence').endswith(';NOSYNC\nMine >NIL:\n;ENDNOSYNC\n'); gui(d, gad(CHECK), 'expect 0 to publish, 0 to fetch, 0 settings'); gui(d, gad(DIFF), 'expect Nothing new')
gui(d, gad(SETTINGS), gad(206), key(RIGHT), key(DOWN), shot('never_open'), key(SPACE), shot('never_tick'), gad(DONE), gad(207), 'expect settings are saved')
assert 'Never=C/Dir\n' in get(d + '/S/SetupSync/Machine'), get(d + '/S/SetupSync/Machine')
# out of the ignore pack again
roots = sorted([x for x in os.listdir(d) if os.path.isdir(d + '/' + x)], key=str.lower); at = roots.index('Mine')
gui(d, gad(SETTINGS), gad(206), key(DOWN, at + 2), shot('unig_before'), key(SPACE), shot('unig_after'), gad(DONE), 'expect not ignored any more', 'gad Go on', gad(208)); gui(d, gad(CHECK), 'expect 2 to publish')
# + is only what is ticked in the drawer; a double click takes all of it
e = W + '/plus'; os.makedirs(e); gui(a, gad(NEW), 'set 200 ' + e, 'set 201 E', gad(207), 'gad Catch up all', gad(DONE), 'expect is ready'); put(e + '/C/extra', 'x'); put(e + '/New2/a', 'x'); put(e + '/S/thing', 'x')
box = ['wclick 34 32']; out = gui(e, gad(DIFF), shot('plus'), box, shot('plus_off'), box, shot('plus_all'), key(DOWN, 1), key(SPACE), shot('plus_less'), gad(CANCEL))
gui(e, gad(DIFF), box, box, gad(DONE), 'gad Ignore them', 'expect This machine ignores'); k = {r['path']: r['flags'] for r in ssformat.catalog(e + '/S/SetupSync/Kits/Ignore pack.cat')[1]}
assert k['C'] == 0 and k['C/Dir'] == 0 and k['S'] == 4 and k['New2'] == 0, k
print('ok   create ignore')

# roll back: the machine that installed and published it, and one that fetched it; then all
put(d + '/Graphics/ADPro/ADPro', 'adpro'); put(d + '/Libs/dctv.library', 'dctv'); put(d + '/S/Startup-Sequence', get(d + '/S/Startup-Sequence') + 'Assign ADPRO: x\n', 1700080000)
gui(d, gad(UPDATE), gad(DONE), 'expect DONE') if '0 to fetch' not in cli('STATUS', 'SYS=' + d) else None
gui(d, gad(PUBLISH), 'set %d ADPro installed' % COMMENT, gad(DONE), 'expect Published revision'); top = max(int(x[1:7]) for x in os.listdir(W + '/nas/os/Revs') if x.endswith('.cat'))
put(d + '/Graphics/ADPro/ADPro', 'changed by itself', 1700090000)
gui(d, gad(ROLL), shot('roll_list'), gad(DONE), shot('roll_review'), gad(DONE), 'gad Delete them', 'expect Roll back to revision %d' % (top - 1), shot('roll_ask'), 'gad Cancel', 'expect Called off'); assert get(d + '/Libs/dctv.library')
gui(d, gad(ROLL), gad(DONE), gad(DONE), 'gad Delete them', 'gad Only this machine', 'expect at revision %d' % (top - 1), shot('roll_done')); assert not os.path.exists(d + '/Graphics') and not get(d + '/Libs/dctv.library') and 'ADPRO' not in get(d + '/S/Startup-Sequence')
gui(d, gad(UPDATE), gad(DONE), 'expect at revision %d' % top); assert get(d + '/Graphics/ADPro/ADPro') == 'adpro'
gui(d, gad(ROLL), gad(DONE), gad(DONE), 'gad Delete them', 'gad All machines', 'expect at revision %d now' % (top + 1)); assert not os.path.exists(d + '/Graphics'); gui(d, gad(CHECK), 'expect 0 to publish, 0 to fetch')
print('ok   roll back')

# out of the master: nobody loses it, nobody gets it, and back again
n0 = max(int(x[1:7]) for x in os.listdir(W + '/nas/os/Revs') if x[-4:] == '.cat')
gui(a, gad(MASTER), shot('master'), key(DOWN, 1), key(SPACE), shot('master_un'), gad(DONE), 'expect 1 taken out or put back', shot('master_done'))
r = cat(n0 + 1); assert [p for p in r if r[p]['flags'] & 4] == ['C/Dir'], [p for p in r if r[p]['flags'] & 4]
gui(a, gad(UPDATE), 'expect DONE'); assert get(a + '/C/Dir'); gui(a, gad(CHECK), 'expect 0 to publish, 0 to fetch')
gui(a, gad(MASTER), key(DOWN, 1), key(SPACE), gad(DONE), 'expect 1 taken out or put back'); assert not [p for p in cat(n0 + 2) if cat(n0 + 2)[p]['flags'] & 4]
gui(a, gad(UPDATE), 'expect DONE'); gui(a, gad(CHECK), 'expect 0 to publish, 0 to fetch'); gui(a, gad(MASTER), gad(CANCEL), 'expect Called off')
print('ok   out of the master and back')

# publish with a file unticked and a comment
put(a + '/Un/one', '1'); put(a + '/Un/two', '2')
gui(a, gad(PUBLISH), shot('publish'), 'expect This is sent to the master', key(DOWN, 1), key(SPACE), shot('publish_part'), 'set %d Second "try"' % COMMENT, gad(DONE), 'expect You unticked 1.', shot('unticked'), 'gad Only this time', 'expect Published revision %d' % (n0 + 3), shot('main_done'))
r = cat(n0 + 3); assert 'Un/two' in r and 'Un/one' not in r and 'Comment=Second "try"' in get(W + '/nas/os/Revs/r%06d.txt' % (n0 + 3)), [x for x in r if 'Un' in x]
gui(a, gad(PUBLISH), gad(DONE), 'expect Published'); print('ok   publish, one unticked, a comment')

# an update that was interrupted
put(a + '/Z/z', 'z'); gui(a, gad(PUBLISH), gad(DONE), 'expect Published')
for n in range(15, 120):                                                 # until one leaves a plan
    subprocess.run([CLI + '-faults', 'UPDATE', 'YES', 'SYS=' + c], env=dict(os.environ, SS_CRASH=str(n)), capture_output=True)
    if [x for d in os.walk(c + '/S/SetupSync/Undo') for x in d[2] if x == 'Plan']: break
assert 'UPDATE INTERRUPTED' in gui(c), 'no plan at that crash point'
gui(c, gad(CHECK), 'expect was interrupted', shot('interrupted'), 'gad Finish it', 'expect 0 to publish, 0 to fetch', 'gad OK', 'expect The update is finished'); assert get(c + '/Z/z') == 'z'
print('ok   interrupted update')

gui(a, gad(SETTINGS), 'expect too small', size='640x200')         # with this 13 pixel font
for size in ('640x256', '1280x720'): gui(a, gad(SETTINGS), shot('settings_' + size), gad(208), shot('main_' + size), gad(ABOUT), 'expect github', size=size)
put(a + '/C/Dir', 'x' * 9, 1700010000); gui(a, gad(PUBLISH), shot('publish_640x200'), gad(DONE), 'expect Published', size='640x200')
assert 'Machine: B' in gui(a, gad(SYSTEM), 'set %d %s' % (PATH, b), gad(DONE))
z = W + '/fresh'; put(z + '/C/x', 'x'); out = gui(a, gad(SYSTEM), 'set %d %s' % (PATH, z), gad(DONE), 'expect This machine', gad(208), shot('system_back')); assert 'Machine: A' in out and grey(out) == {STOP, STARTER}, out      # not set up: back
out = gui(a, gad(SYSTEM), 'set %d %s' % (PATH, z), gad(DONE), 'set 201 Z', 'set 203 ' + W + '/nas/os', gad(207), 'expect settings are saved'); assert 'Machine: Z' in out and grey(out) == {STOP, STARTER}, out
cli('SETUP', 'SYS=' + a, 'DESCRIPTION=' + 'long words ' * 7); gui(a, shot('long_name'))
new = W + '/nas/new'; os.makedirs(new); y = W + '/ym'; put(y + '/C/x', 'x'); put(y + '/Libs/version.library', b'version 45.1 (1.1.2005)'); cli('SETUP', 'SYS=' + y, 'MACHINE=Y', 'MASTER=' + new)
out = gui(a, gad(SYSTEM), 'set %d %s' % (PATH, y), gad(DONE)); assert 'Machine: Y' in out and grey(out) == set(range(1, 15)) - {SETTINGS, ABOUT, PACKAGE, STARTER, SYSTEM}, out      # and back from there
out = gui(y, gad(STARTER), 'gad Go on', gad(DONE), 'expect The ground install is on the master', 'gad OK'); assert grey(out) == {STOP, STARTER}, out; assert grey(gui(y)) == {STOP, STARTER}
# after a new machine: the settings of the system it was made from stay, or go with all that is known
t1, t2 = W + '/t1', W + '/t2'; os.makedirs(t1); os.makedirs(t2); had = get(y + '/S/SetupSync/Machine'); reg = new + '/Machines/Y.txt'; assert os.path.exists(reg)
out = gui(y, gad(NEW), 'set 200 ' + t1, 'set 201 T1', gad(207), gad(DONE), 'expect is ready', 'gad OK', 'expect Wipe the SetupSync settings', shot('wipe'), 'gad Keep them'); assert get(y + '/S/SetupSync/Machine') == had and 'Machine: Y' in out, out
gui(y, gad(NEW), 'set 200 ' + t2, 'set 201 T2', gad(207), gad(DONE), 'expect is ready', 'gad OK', 'gad Wipe them', 'expect This machine', shot('wiped'), gad(208), 'expect are wiped')
assert not os.path.exists(y + '/S/SetupSync') and get(y + '/C/x') == 'x' and not os.path.exists(reg) and 'Name=T2' in get(t2 + '/S/SetupSync/Machine') and os.path.exists(new + '/Machines/T2.txt')
gui(y, 'expect This machine', 'set 201 Y', 'set 203 ' + new, gad(207), 'expect settings are saved', gad(CHECK), 'expect 0 to publish, 0 to fetch'); gui(y, gad(UPDATE), 'expect at revision 1'); put(y + '/C/new', 'n'); gui(y, gad(PUBLISH), gad(DONE), 'expect Published revision 2')      # the same name again
# Install only: machines from a system that is not set up, and nothing is left on it
q = W + '/tool'; put(q + '/C/x', 'x'); t3, t4 = W + '/t3', W + '/t4'; os.makedirs(t3); os.makedirs(t4); ONLY = 210
out = gui(q, 'expect This machine', shot('only'), 'set 203 ' + new, gad(ONLY), 'expect A new machine', shot('only_new'), 'set 200 ' + t3, 'set 201 T3', gad(207), 'gad Catch up all', gad(DONE), 'expect is ready', 'gad OK',
          gad(NEW), 'expect A new machine', 'set 200 ' + t4, 'set 201 T4', gad(207), 'gad Ground only', gad(DONE), 'expect is ready', 'gad OK', shot('only_main'))
assert grey(out) == set(range(1, 15)) - {SETTINGS, ABOUT, PACKAGE, NEW} and 'Wipe' not in out and not os.path.exists(q + '/S'), out
assert get(t3 + '/C/new') == 'n' and not get(t4 + '/C/new') and get(t4 + '/C/x') == 'x' and 'Name=T4' in get(t4 + '/S/SetupSync/Machine') and new in get(t4 + '/S/SetupSync/Machine')
out = gui(q, gad(ONLY), 'expect A new machine', gad(208)); assert NEW not in grey(out) and not os.path.exists(q + '/S'), out
assert 'Install only' not in gui(y, gad(SETTINGS), 'dump', gad(208))
print('ok   small screens, other system, wipe, install only')

# a disk package: installed from a system that is not set up, then only fetched from
def pack(): p = subprocess.run([sys.executable, '-B', HERE + '/../Web-Distribution/package.py', W + '/pk.cfg', 'release', '--yes', '-m', 'x'], capture_output=True); assert p.returncode == 0, p.stderr
src, pn, pk, fr, em = W + '/src', W + '/pn', W + '/pk', W + '/friend', W + '/empty'; [os.makedirs(x) for x in (pn, fr, em)]
put(src + '/C/x', 'x'); put(src + '/Tools/own', 'one'); put(src + '/S/Startup-Sequence', 'boot\n'); put(src + '/Libs/version.library', b'version 45.1 (1.1.2005)')
cli('SETUP', 'SYS=' + src, 'MACHINE=Src', 'MASTER=' + pn); cli('PUBLISH', 'GROUND', 'YES', 'SYS=' + src)
open(W + '/pk.cfg', 'w').write('[package]\nname = My Disk\nmaster = %s\nbuild = %s\nclock = ignore\nignore =\n  Tools/own\n' % (pn, pk)); pack()
DPK, CLK = 211, 212; os.environ['AMIBACKUP_NOW'] = '1978-01-01 00:07'
gui(q, 'gad OK', 'expect The screen is too small', 'gad OK', gad(PACKAGE), 'expect A disk package', shot('pk_form_200'), gad(208), size='640x200')      # NTSC: Settings has no room
for size in ('640x256', '640x480'): gui(q, 'gad OK', 'expect This machine', shot('pk_settings_' + size), gad(208), gad(PACKAGE), 'expect A disk package', shot('pk_form_' + size), gad(208), size=size)
out = gui(q, 'gad OK', 'expect This machine', gad(DPK), 'expect A disk package', gad(207), 'expect Which partition', 'gad OK', 'set 200 ' + fr, gad(207), 'expect Where is the disk package', 'gad OK',
          'set 203 http://x y/', gad(207), 'expect not an address', 'gad OK', 'set 203 ' + pn, gad(207), 'expect There is no disk package in', 'gad OK', 'set 203 ' + fr, gad(207), 'expect itself', 'gad OK',
          'set 203 ' + pk, gad(207), 'expect installed on the new', gad(DONE), 'expect is ready', 'gad OK', shot('pk_done'))
assert 'Release 1 of My Disk' in out and 'Wipe' not in out and not os.path.exists(q + '/S') and get(fr + '/C/x') == 'x' and 'Name=My Disk\n' in get(fr + '/S/SetupSync/Machine'), out
gui(q, 'gad OK', gad(208), gad(PACKAGE), 'set 200 ' + fr, 'set 203 ' + pk, gad(207), 'expect is not empty')
before = {x: open(os.path.join(d_, x), 'rb').read() for d_, _, fs in os.walk(pk) for x in fs}
put(src + '/C/x', 'x2', 1700000900); put(src + '/Tools/own', 'two', 1700000900); cli('PUBLISH', 'YES', 'SYS=' + src); pack(); after = {x for d_, _, fs in os.walk(pk) for x in fs}
out = gui(fr, shot('pk_main'), gad(UPDATE), 'expect This comes from the master', gad(DONE), 'expect revision 2', 'gad OK'); assert grey(out) == {PUBLISH, STARTER, MASTER, STOP} and 'is not set' not in out, out
assert get(fr + '/C/x') == 'x2' and get(fr + '/Tools/own') == 'one' and {x for d_, _, fs in os.walk(pk) for x in fs} == after
gui(fr, gad(SETTINGS), 'expect This machine', shot('pk_own_settings'), gad(CLK), gad(207), 'expect settings are saved'); assert 'Clock=Ask' in get(fr + '/S/SetupSync/Machine')
gui(fr, 'expect is not set', 'gad OK', gad(SETTINGS), gad(CLK), gad(207), 'expect settings are saved'); assert 'Clock=Ignore' in get(fr + '/S/SetupSync/Machine'); gui(fr, gad(UPDATE), 'expect othing to fetch')
del os.environ['AMIBACKUP_NOW']; gui(fr, gad(ROLL), key(DOWN), gad(DONE), 'expect Rolling back', gad(DONE), 'expect revision 1'); assert get(fr + '/C/x') == 'x'
print('ok   disk package')

# the same from a web server: installed, updated, the address from a small drawer, a drawer that knows the web
import base64, functools, http.server, threading
class Quiet(http.server.SimpleHTTPRequestHandler):
    want = None
    def log_message(self, *a): pass
    def send_head(self):
        if self.want and self.headers.get('Authorization') != 'Basic ' + base64.b64encode(self.want).decode(): self.send_response(401); self.end_headers(); return None
        return super().send_head()
web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=W)); threading.Thread(target=web.serve_forever, daemon=True).start(); URL = 'http://127.0.0.1:%d/pw/' % web.server_port
pw, lk = W + '/pw', W + '/link'; open(W + '/pk.cfg', 'w').write('[package]\nname = Web Disk\nmaster = %s\nbuild = %s\naddress = %s\nclock = ignore\n' % (pn, pw, URL)); pack()
subprocess.run([sys.executable, '-B', HERE + '/../Web-Distribution/package.py', W + '/pk.cfg', 'link', lk], check=True, capture_output=True)
f1, f2, f3 = W + '/f1', W + '/f2', W + '/f3'; [os.makedirs(x) for x in (f1, f2, f3)]
def dep(to, src, *more): return gui(q, gad(DPK), 'set 200 ' + to, 'set 203 ' + src, gad(207), 'expect installed on the new', gad(DONE), 'expect is ready', 'gad OK', *more)
out = gui(q, gad(DPK), 'set 200 ' + f1, 'set 203 https://a/b', gad(207), 'expect not an address', 'gad OK', 'set 203 ' + URL + 'none', gad(207), 'expect is not there', 'gad OK'); assert os.listdir(f1) == ['S']
out = dep(f1, URL); assert 'Name=Web Disk\n' in get(f1 + '/S/SetupSync/Machine') and get(f1 + '/C/x') == 'x2' and 'of Web Disk' in out and not os.path.exists(q + '/S'), out
up = W + '/unpacked'; os.makedirs(up); shutil.copytree(lk, up + '/Web Disk-Web'); dep(f2, up); assert 'Master=' + URL in get(f2 + '/S/SetupSync/Machine')
dep(f3, pw, 'expect Where does the new disk', shot('web_where'), 'gad The web'); assert 'Master=' + URL in get(f3 + '/S/SetupSync/Machine') and os.path.exists(f3 + '/S/SetupSync/Web/Package')
put(src + '/C/x', 'x3', 1700001900); cli('PUBLISH', 'YES', 'SYS=' + src); pack()
for f in (f1, f3):
    out = gui(f, 'expect Check and Update look', shot('web_main'), gad(UPDATE), 'expect This comes from the master', gad(DONE), 'expect revision 2', 'gad OK'); assert get(f + '/C/x') == 'x3' and grey(out) == {PUBLISH, STARTER, MASTER, STOP}, out
gui(f1, gad(HISTORY), gad(ROLL), key(DOWN), gad(DONE), 'expect Rolling back', gad(DONE), 'expect revision 1'); assert get(f1 + '/C/x') == 'x2'
gui(fr, gad(SETTINGS), 'set 203 ' + lk, gad(207), 'expect settings are saved'); assert 'Master=' + URL in get(fr + '/S/SetupSync/Machine')
Quiet.want = b'ann:secret'; f4 = W + '/f4'; os.makedirs(f4); USER, PASS = 213, 214
out = gui(f1, gad(UPDATE), 'expect Name and password', shot('web_login'), gad(208), 'expect needs a name', 'gad OK'); assert not os.path.exists(f1 + '/S/SetupSync/Login')
gui(f1, gad(UPDATE), 'expect Name and password', 'set 213 ann', 'set 214 bad', 'expect Name and password', shot('web_wrong'), 'set 214 secret', 'expect This comes from the master', gad(DONE), 'expect revision 2', 'gad OK'); assert 'Scrambled=c2VjcmV0\n' in get(f1 + '/S/SetupSync/Login')
gui(f1, gad(UPDATE), 'expect othing to fetch', 'gad OK'); gui(f1, gad(ROLL), key(DOWN), gad(DONE), 'expect Rolling back', gad(DONE), 'expect revision 1')
gui(q, gad(DPK), 'set 200 ' + f4, 'set 203 ' + lk, gad(207), 'expect Name and password', 'set 213 ann', 'set 214 secret', 'expect installed on the new', gad(DONE), 'expect is ready', 'gad OK'); assert 'User=ann' in get(f4 + '/S/SetupSync/Login') and not os.path.exists(q + '/S')
KEEP, LOGIN = 215, 216; LF = f1 + '/S/SetupSync/Login'
gui(f1, gad(SETTINGS), gad(LOGIN), 'expect Name and password', shot('web_settings'), 'set 213 bob', 'set 214 other', gad(208), 'dump'); assert 'User=bob\nScrambled=b3RoZXI=\n' in get(LF)
out = gui(f1, gad(SETTINGS), gad(LOGIN), 'dump', 'set 213 ann', gad(207), gad(208)); assert 'other' not in out and 'User=ann\nScrambled=b3RoZXI=\n' in get(LF)
gui(f1, gad(SETTINGS), gad(LOGIN), 'set 213 ', gad(207), gad(208)); assert not os.path.exists(LF)
gui(f1, gad(UPDATE), 'expect Name and password', gad(KEEP), 'set 213 ann', 'set 214 secret', 'expect This comes from the master', gad(405), gad(CHECK), 'expect to fetch'); assert not os.path.exists(LF)          # once, for as long as it runs
gui(f1, gad(UPDATE), 'expect Name and password', gad(208), 'gad OK')
web.shutdown(); web.server_close(); out = gui(f1, gad(UPDATE), 'expect Cannot connect', 'gad OK'); assert get(f1 + '/C/x') == 'x2'
print('ok   disk package on the web')
shutil.rmtree(W)
