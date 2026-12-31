#!/usr/bin/env python3
"""
Make a disk package of a SetupSync master: a whole disk that others install and
then keep up to date from a web server or a directory. They can only fetch.

    package.py example > mydisk.cfg       a settings file to fill in
    package.py mydisk.cfg preview [REV]   what a release would send
    package.py mydisk.cfg release [REV]   make the next release and upload it
    package.py mydisk.cfg upload          upload what is made already
    package.py mydisk.cfg lha [FILE]      the whole package as one archive
    package.py mydisk.cfg link [DIR]      a small drawer that only knows the address
    package.py mydisk.cfg starter [FILE]  an archive for a new user: SetupSync and that drawer
    package.py mydisk.cfg check           read back everything that was made
    package.py mydisk.cfg list            the releases

    -m TEXT       what is new, shown to the users (else the comment of the revision)
    --yes         do not ask
    --no-upload   release: only make it
    --all         preview and release: show every file

REV is a revision of the master, normally the newest. The master is only read.
Needs Python 3.8, and rsync for uploading. The web server needs nothing but the
files and SSH with rsync. See README.md; the files of a package are described in
docs/FORMAT.md of SetupSync. publish.py is a window for this.
"""
import argparse, base64, configparser, datetime, difflib, os, re, secrets, shutil, struct, subprocess, sys, tempfile, urllib.error, urllib.request, zlib

EXAMPLE = """\
# Settings of one disk package, for package.py of SetupSync.
# A comment starts with # and a space.
# Keep this file to yourself: it holds the address of the package.
[package]
# What the users see.
name = My Disk

# The SetupSync master, as this computer sees it. It is only read.
master = /mnt/nas/SetupSync/MyDisk

# The finished package is made here. Keep this directory: the next release
# builds on it.
build = ~/packages/mydisk

# Where the users fetch it, http://. Leave it empty for a package that is
# only given away as an archive.
address = http://www.example.com/disks/a-long-secret-name/

# Where rsync puts it: user@host:/directory, or a directory on this computer.
upload = user@www.example.com:/var/www/html/disks/a-long-secret-name

# Only if the web server asks for a login: name:password, to check after an upload that
# the users can fetch it. It is used for nothing else and is not in the package. It is
# readable here, so make a login of its own for it, and keep others out of this file.
login =

# SetupSync for the Amiga, for "starter". Empty: the one beside package.py.
program =

# Never part of the package. Paths or AmigaDOS patterns, one per line, indented.
exclude =
#    Tools/Private
#    #?.key

# Installed with the disk, but never changed by an update. One per line.
ignore =
#    Devs/NetInterfaces

# Groups of settings that updates skip on the users' disks: Screenmodes RTG AHI Network CPU
# Drives Printer Look Language Icons. A new disk has them all, and everything that is not
# skipped is kept up to date. Every user can change that in Settings.
skip = Network

# "ignore": SetupSync does not ask about a clock that is not set, for machines without
# one. The users can change that for themselves.
clock = ask

# Largest size of a data file, in megabytes.
split = 8
"""

HERE = os.path.dirname(os.path.abspath(__file__))
FILE, DIR = 1, 2
STARTER, OUT = 2, 4                      # record flags
GROUPS = 'Screenmodes RTG AHI Network CPU Drives Printer Look Language Icons'.split()       # src/rules.c
WHOLE = re.compile(r'S/([^/]*STARTUP[^/]*|MULTIBOOT[^/]*\.CFG)')         # each machine has its own
PROT = 0xEF                              # the protection bits that count


class Stop(Exception):
    pass


# ---------------------------------------------------------------- the formats

def upper(s):
    """Upper case as AmigaDOS sees it."""
    return ''.join(chr(ord(c) - 32) if 'a' <= c <= 'z' or ('\xe0' <= c <= '\xfe' and c != '\xf7') else c for c in s)


def order(path):
    return [0 if c == '/' else ord(c) + 1 for c in upper(path)]


class Reader:
    def __init__(self, data, name):
        self.b, self.p, self.name = data, 0, name

    def take(self, n):
        if self.p + n > len(self.b):
            raise Stop('%s is damaged (too short)' % self.name)
        self.p += n
        return self.b[self.p - n:self.p]

    def num(self, fmt):
        return struct.unpack('>' + fmt, self.take(struct.calcsize('>' + fmt)))

    def text(self):
        return self.take(self.num('H')[0]).decode('latin-1')


def text(s):
    b = s.encode('latin-1')
    return struct.pack('>H', len(b)) + b


class Rec:
    """One line of a catalog."""
    __slots__ = 'type flags path size prot date crc comment link rev vol off'.split()

    def copy(self):
        r = Rec()
        for k in self.__slots__:
            setattr(r, k, getattr(self, k))
        return r

    def pack(self):
        return (struct.pack('>BB', self.type, self.flags) + text(self.path)
                + struct.pack('>II3II', self.size, self.prot, *self.date, self.crc)
                + text(self.comment) + text(self.link) + struct.pack('>IHI', self.rev, self.vol, self.off))


def read_catalog(path):
    """(date, [Rec])"""
    try:
        with open(path, 'rb') as f:
            b = f.read()
    except OSError as e:
        raise Stop('Cannot read %s: %s' % (path, e.strerror))
    r = Reader(b, path)
    if r.take(4) != b'SSKC' or r.num('H') != (1,) or r.take(2) != b'M\0':
        raise Stop('%s is not a file list of a master this program knows' % path)
    r.num('I')
    date = r.num('3I')
    r.text()
    recs = []
    while b[r.p:r.p + 4] != b'SSKZ':
        e = Rec()
        e.type, e.flags = r.num('BB')
        if not 1 <= e.type <= 5:
            raise Stop('%s is damaged' % path)
        e.path = r.text()
        e.size, e.prot = r.num('II')
        e.date = r.num('3I')
        e.crc, = r.num('I')
        e.comment, e.link = r.text(), r.text()
        e.rev, e.vol, e.off = r.num('IHI')
        recs.append(e)
    r.take(4)
    if r.num('I') != (len(recs),):
        raise Stop('%s is damaged (number of files)' % path)
    if zlib.crc32(b[:r.p]) != r.num('I')[0] or r.p != len(b):
        raise Stop('%s is damaged (checksum)' % path)
    return date, recs


def write_catalog(path, rev, date, name, recs):
    b = bytearray(b'SSKC' + struct.pack('>HBBI3I', 1, ord('M'), 0, rev, *date) + text(name[:31]))
    for r in recs:
        b += r.pack()
    b += b'SSKZ' + struct.pack('>I', len(recs))
    b += struct.pack('>I', zlib.crc32(b))
    write_file(path, bytes(b))


def write_file(path, data):
    """All of it or nothing."""
    with open(path + '.tmp', 'wb') as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(path + '.tmp', path)


def cat_path(top, rev):
    return os.path.join(top, 'Revs', 'r%06d.cat' % rev)


def vol_path(top, rev, vol):
    return os.path.join(top, 'Revs', 'r%06d-F.%03d' % (rev, vol))


class Volumes:
    """Reads entries out of data files."""
    def __init__(self, top):
        self.top, self.key, self.f = top, None, None

    def close(self):
        if self.f:
            self.f.close()
        self.f = self.key = None

    def entry(self, r):
        """(the entry of r as it is stored, its contents). Checked; the contents are
        None if they are XPK packed, which cannot be checked here."""
        where = 'r%d: %s' % (r.rev, r.path)
        if self.key != (r.rev, r.vol):
            self.close()
            try:
                self.f = open(vol_path(self.top, r.rev, r.vol), 'rb')
            except OSError as e:
                raise Stop('%s: cannot open its data: %s' % (where, e.strerror))
            self.key = r.rev, r.vol
            if self.f.read(4) != b'ABKV':
                raise Stop('%s: %s is not a data file' % (where, self.f.name))
        self.f.seek(r.off)
        out = bytearray()

        def take(n):
            b = self.f.read(n)
            if len(b) != n:
                raise Stop('%s: the data is cut off' % where)
            out.extend(b)
            return b

        h = take(34)
        if h[:4] != b'ABKE' or h[4] != FILE or h[6:8] != b'\0\0':
            raise Stop('%s: its data is not where it should be' % where)
        if take(struct.unpack('>H', h[32:34])[0]).decode('latin-1') != r.path:
            raise Stop('%s: the data there is of another file' % where)
        crc = total = 0
        body = []
        while True:
            n, raw = struct.unpack('>II', take(8))
            if not n and not raw:
                break
            data = take(n & 0x7FFFFFFF)
            if n >> 31:
                body = None
            elif n != raw:
                raise Stop('%s: the data is damaged' % where)
            crc = zlib.crc32(data, crc)
            total += raw
            if body is not None:
                body.append(data)
        size, want, status = struct.unpack('>III', take(12))
        if size != r.size or total != r.size or want != r.crc or status or (body is not None and crc != want):
            raise Stop('%s: the checksum is wrong' % where)
        return bytes(out), None if body is None else b''.join(body)


STARTUP = 'SetupSync-Data/Startup/'


def real(path):
    """The lines of a startup file are kept on the master under a path of their own."""
    return path[len(STARTUP):] if upper(path).startswith(upper(STARTUP)) else path


def make_entry(r, body):
    """An entry for contents that are not on the master."""
    out = bytearray(b'ABKE' + struct.pack('>BBHII3I4x', FILE, 0, 0, r.size, r.prot, *r.date) + text(r.path))
    for i in range(0, len(body), 65536):
        c = body[i:i + 65536]
        out += struct.pack('>II', len(c), len(c)) + c
    return bytes(out + struct.pack('>5I', 0, 0, r.size, r.crc, 0))


def update_lines(whole, lines):
    """A startup file with the lines it should have now. ;NOSYNC blocks in it are not
    among those lines, and stay where they are."""
    def cut(b):
        l = b.split(b'\n')
        return l[:-1] if l[-1] == b'' else l

    def word(l, w):
        l = l.strip().upper()
        return l == w or l[:len(w) + 1] in (w + b' ', w + b'\t')
    view, blocks, inside = [], {}, False                  # blocks[i]: what stands before line i of view
    for l in cut(whole):
        inside = inside or word(l, b';NOSYNC')
        if inside or word(l, b';ENDNOSYNC'):
            blocks.setdefault(len(view), []).append(l)
        else:
            view.append(l)
        if word(l, b';ENDNOSYNC'):
            inside = False
    new = cut(lines)
    a, b = [x.rstrip(b' \t\r') for x in view], [x.rstrip(b' \t\r') for x in new]
    if a == b:
        return whole
    out = []
    for op, i, i2, j, j2 in difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
        if op != 'equal':
            out += new[j:j2]
        for k in range(i, i2):
            out += blocks.get(k, [])
            if op == 'equal':
                out.append(view[k])
    out += blocks.get(len(view), [])
    return b''.join(l + b'\n' for l in out)


# ------------------------------------------------------------------- settings

def pattern(p):
    """An AmigaDOS pattern (#? ? *) as a regular expression; it also matches
    everything in a drawer of that name."""
    out, i = '', 0
    p = upper(p.strip().strip('/'))
    while i < len(p):
        if p[i:i + 2] == '#?':
            out, i = out + '.*', i + 2
            continue
        out += {'*': '.*', '?': '.'}.get(p[i], re.escape(p[i]))
        i += 1
    return re.compile('(?:' + out + ')(?:/.*)?', re.S)


class Settings:
    def __init__(self, path):
        c = configparser.ConfigParser(interpolation=None, comment_prefixes=('# ', ';'))     # #?.key is a pattern
        try:
            with open(path, encoding='utf-8') as f:
                c.read_file(f)
            s = c['package']
        except (OSError, UnicodeError, configparser.Error, KeyError) as e:
            raise Stop('Cannot use the settings %s: %s' % (path, e))
        known = {'name', 'master', 'build', 'address', 'upload', 'login', 'exclude', 'ignore', 'skip', 'clock', 'split', 'program'}
        if set(s) - known:
            raise Stop('%s: unknown setting: %s' % (path, ', '.join(sorted(set(s) - known))))

        def lines(key):
            return [l.strip() for l in s.get(key, '').splitlines() if l.strip()]

        def place(key):
            v = s.get(key, '').strip()
            if not v:
                raise Stop('%s: "%s" is missing' % (path, key))
            return os.path.abspath(os.path.expanduser(v))
        self.name = s.get('name', '').strip()
        self.address = s.get('address', '').strip()
        self.upload = s.get('upload', '').strip()
        self.login = s.get('login', '').strip()
        if self.login and not re.fullmatch(r'[^:\x00-\x1f]+:[^\x00-\x1f]+', self.login):
            raise Stop('%s: "login" must be like name:password' % path)
        self.master, self.build = place('master'), place('build')
        self.program = os.path.abspath(os.path.expanduser(s.get('program', '').strip() or next(
            (x for x in (os.path.join(HERE, 'SetupSync'), os.path.join(HERE, '..', 'out', 'SetupSync')) if os.path.isfile(x)), os.path.join(HERE, 'SetupSync'))))
        self.exclude = [pattern(x) for x in lines('exclude')]
        self.ignore = lines('ignore')
        if len(self.ignore) > 64 or any(len(x) >= 160 or '\t' in x for x in self.ignore):
            raise Stop('%s: "ignore" takes at most 64 lines of 159 characters' % path)
        self.skip = []
        for x in s.get('skip', '').replace(',', ' ').split():
            g = [y for y in GROUPS if y.lower() == x.lower()]
            if x.lower() == 'startup':
                raise Stop('%s: startup files are not skipped as a group: only their changed lines are sent.\nUse "ignore" for one of them' % path)
            if not g:
                raise Stop('%s: there is no group "%s" to skip. There are: %s' % (path, x, ' '.join(GROUPS)))
            self.skip += [y for y in g if y not in self.skip]
        self.clock = s.get('clock', 'ask').strip().lower()
        if self.clock not in ('ask', 'ignore'):
            raise Stop('%s: "clock" must be ask or ignore' % path)
        if not re.fullmatch(r'[^\x00-\x1f/:\\]{1,30}', self.name):
            raise Stop('%s: the name must have 1 to 30 characters, without / : \\' % path)
        if self.address and not re.fullmatch(r'http://[^/\s@]+/\S*', self.address):
            raise Stop('%s: the address must be like http://host/directory/, without a login in it' % path)
        if self.address and not self.address.endswith('/'):
            self.address += '/'
        if len(self.address) > 250:
            raise Stop('%s: the address is too long' % path)
        try:
            '\n'.join([self.name, self.address, self.login] + self.ignore).encode('latin-1')
        except UnicodeError:
            raise Stop('%s: the Amiga only knows characters of ISO-8859-1' % path)
        try:
            self.split = int(s.get('split', '8'))
        except ValueError:
            self.split = 0
        if not 1 <= self.split <= 2000:
            raise Stop('%s: "split" must be 1 to 2000' % path)
        a, b = os.path.realpath(self.master), os.path.realpath(self.build)
        if os.path.commonpath([a, b]) in (a, b):
            raise Stop('%s: "build" and "master" must be separate directories' % path)

    def excluded(self, path):
        p = upper(real(path))
        return any(x.fullmatch(p) for x in self.exclude)


class Package:
    """The text file `Package`: the only file that changes, and the last one
    written and uploaded. What it does not name does not exist yet."""
    def __init__(self, top):
        self.top, self.id, self.revs = top, '', []        # revs: (number, date, bytes, comment)
        self.path = os.path.join(top, 'Package')
        self.data = None
        try:
            with open(self.path, 'rb') as f:
                self.data = f.read()
        except FileNotFoundError:
            return
        except OSError as e:
            raise Stop('Cannot read %s: %s' % (self.path, e.strerror))
        l = self.data.decode('latin-1').split('\n')
        if l[0] != 'SetupSync package 1' or l[-2:] != ['End', '']:
            raise Stop('%s is damaged, or of a newer version' % self.path)
        for x in l[1:-2]:
            key, _, v = x.partition('=')
            if key == 'Id':
                self.id = v
            elif key == 'Release':
                m = re.fullmatch(r'(\d+) (\S+ \S+) (\d+) ?(.*)', v)
                if not m or int(m[1]) != len(self.revs) + 1:
                    raise Stop('%s is damaged' % self.path)
                self.revs.append((int(m[1]), m[2], int(m[3]), m[4]))
        if not re.fullmatch('[0-9a-f]{8}', self.id) or not self.revs:
            raise Stop('%s is damaged' % self.path)

    @property
    def last(self):
        return len(self.revs)

    def render(self, cfg):
        l = ['SetupSync package 1', 'Name=' + cfg.name, 'Id=' + self.id]
        if cfg.address:
            l.append('Address=' + cfg.address)
        if cfg.clock == 'ignore':
            l.append('Clock=Ignore')
        l.append('Skip=' + ' '.join(cfg.skip))
        l += ['Ignore=' + x for x in cfg.ignore]
        l += [('Release=%d %s %d %s' % r).rstrip() for r in self.revs]
        return '\n'.join(l + ['End', '']).encode('latin-1')


# -------------------------------------------------------------------- release

PRIVATE = [pattern(x) for x in (
    'Devs/NetInterfaces/#?', 'Devs/Internet', 'Devs/iSCSI.config', 'S/Network-Startup', 'S/PPP-Configurations',
    'Prefs/Env-Archive/HOST#?', 'Prefs/Env-Archive/USER#?', '#?wireless.prefs', '#?.key', '#?.keyfile', '#?/Keyfiles/#?', 'Keyfiles/#?')]
SECRET = re.compile(rb'(?i)(pass(word|wd|phrase)?|psk|secret)"?[ \t]*[=:][ \t]*[^\s;]|[a-z]+://[^\s/:@]+:[^\s/@]+@')


SOURCES = ('.C', '.H', '.S', '.ASM', '.AB3', '.BB2', '.E', '.GUIDE', '.README')      # they only talk about passwords


def suspicious(path, body):
    """Why this file may be private, or None."""
    name = upper(path)
    if name.endswith('.INFO'):
        return None
    if any(x.fullmatch(upper(real(path))) for x in PRIVATE):
        return 'usually private'
    # Only text: a program with the word in it says nothing.
    if not name.endswith(SOURCES) and body is not None and len(body) <= 65536 and b'\0' not in body and SECRET.search(body):
        return 'holds something like a password'
    return None


def newest(master):
    try:
        names = os.listdir(os.path.join(master, 'Revs'))
    except OSError as e:
        raise Stop('Cannot read the master %s: %s' % (master, e.strerror))
    n = [int(m[1]) for m in (re.fullmatch(r'r(\d{6})\.cat', x, re.I) for x in names) if m]
    if not n:
        raise Stop('Nothing is published on the master %s' % master)
    return max(n)


def note(master, rev):
    """The comment of a revision of the master."""
    try:
        with open(os.path.join(master, 'Revs', 'r%06d.txt' % rev), encoding='latin-1') as f:
            for l in f:
                if l.startswith('Comment='):
                    return l[8:].strip()
    except OSError:
        pass
    return ''


def source_skips(master, rev):
    """The groups that the machine that published this revision does not sync."""
    try:
        with open(os.path.join(master, 'Revs', 'r%06d.txt' % rev), encoding='latin-1') as f:
            name = re.search(r'^Machine=(.*)$', f.read(), re.M)[1]
        with open(os.path.join(master, 'Machines', name + '.txt'), encoding='latin-1') as f:
            return re.search(r'^Skip=(.*)$', f.read(), re.M)[1].split()
    except (OSError, TypeError):
        return []


def same(a, b):
    """Equal to the users: the date alone does not count, as in SetupSync."""
    return ((a.type, a.size, a.crc, a.comment, a.link, a.prot & PROT, a.flags & OUT)
            == (b.type, b.size, b.crc, b.comment, b.link, b.prot & PROT, b.flags & OUT))


class Plan:
    """What the next release will be. Nothing is written yet."""
    def __init__(self, cfg, rev=None):
        self.cfg, self.pkg = cfg, Package(cfg.build)
        if os.path.exists(os.path.join(cfg.master, 'Lock')):
            raise Stop('A machine is publishing to the master now (there is a file "Lock"). Try again later.')
        self.rev = rev or newest(cfg.master)
        self.date, recs = read_catalog(cat_path(cfg.master, self.rev))
        if not os.path.exists(os.path.join(cfg.master, 'Revs', 'Ground')) and not any(r.flags & STARTER for r in recs):
            raise Stop('The master has no ground install, so a disk made from it could not start.\n'
                       'Publish one on the template first (Ground...).')
        old = {}
        self.stored = {}                                  # data that is in the package already
        for n in range(1, self.pkg.last + 1):
            old = {upper(r.path): r for r in read_catalog(cat_path(cfg.build, n))[1]}
            for r in old.values():
                if r.rev:
                    self.stored.setdefault((r.path, r.size, r.crc), (r.rev, r.vol, r.off))
        self.made = {}                                    # contents put together here
        recs = self.startup(recs)
        self.recs, self.fresh, self.changes, self.left = [], [], [], 0
        self.still = 0
        seen = set()
        for r in recs:
            key = upper(r.path)
            if r.flags & STARTER and not WHOLE.fullmatch(key):
                r = r.copy()                              # not for new disks only: updates bring it too
                r.flags &= ~STARTER
            was = old.get(key)
            if r.flags & OUT or cfg.excluded(r.path):
                # Not given away any more. Who has it keeps it, as with a master;
                # what was never given away is not even named.
                self.left += 1
                if not was:
                    continue
                r = was.copy()
                r.flags |= OUT
            elif r.type == FILE and r.size:
                r = r.copy()
                have = self.stored.get((r.path, r.size, r.crc))
                if have:
                    r.rev, r.vol, r.off = have
                else:
                    self.fresh.append(r)
            seen.add(key)
            self.recs.append(r)
            if r.flags & OUT:
                if not was.flags & OUT:
                    self.changes.append(('taken out', r))
                    self.still += r.type == FILE
            elif not was or was.flags & OUT:
                self.changes.append(('new', r))
            elif not same(was, r):
                self.changes.append(('changed' if (was.size, was.crc, was.type, was.link) != (r.size, r.crc, r.type, r.link)
                                     else 'attributes', r))
        for key, was in old.items():
            if key not in seen and not was.flags & OUT:
                self.changes.append(('deleted', was))
        self.recs.sort(key=lambda r: order(r.path))
        # Read everything now: a damaged master must not become half a release.
        self.private, self.packed = [], 0
        v = Volumes(cfg.master)
        try:
            for r in self.fresh:
                _, body = self.entry(v, r)
                self.packed += body is None
                why = suspicious(r.path, body)
                if why:
                    self.private.append((r.path, why))
        finally:
            v.close()

    def startup(self, recs):
        """The master has a startup file as it was at the ground install, and apart from
        it its lines now. A new disk gets the file and then what changed since that
        revision; here both are in the same release, so the file must have the lines.
        One that came after the ground install has only lines: they are the file."""
        now = {upper(real(r.path)): r for r in recs
               if real(r.path) != r.path and r.type == FILE and not r.flags & OUT and not self.cfg.excluded(r.path)}
        v, out = Volumes(self.cfg.master), []
        try:
            for r in recs:
                t = now.get(upper(r.path))
                if t and r.type == FILE and not r.flags & OUT:
                    whole, lines = [v.entry(x)[1] if x.size else b'' for x in (r, t)]
                    if whole is None or lines is None:
                        raise Stop('%s is XPK packed on the master, so its lines cannot be brought up to date' % r.path)
                    body = update_lines(whole, lines)
                    if body != whole:
                        r = r.copy()
                        r.size, r.crc, r.date = len(body), zlib.crc32(body), t.date
                        self.made[r.path, r.size, r.crc] = body
                out.append(r)
            have = {upper(r.path) for r in recs}
            for key, t in now.items():
                if key not in have:
                    r = t.copy()
                    r.path, r.flags = real(t.path), t.flags | STARTER
                    if r.size:
                        body = v.entry(t)[1]
                        if body is None:
                            raise Stop('%s is XPK packed on the master, so a new disk cannot get it' % r.path)
                        self.made[r.path, r.size, r.crc] = body
                    out.append(r)
        finally:
            v.close()
        return out

    def entry(self, v, r):
        body = self.made.get((r.path, r.size, r.crc))
        return v.entry(r) if body is None else (make_entry(r, body), body)

    def show(self, everything=False):
        c = self.cfg
        print('%s: release %d, from revision %d of %s' % (c.name, self.pkg.last + 1, self.rev, c.master))
        if self.pkg.last:
            text = {upper(real(r.path)) for _, r in self.changes if real(r.path) != r.path}
            changes = [('lines' if real(r.path) != r.path and what == 'changed' else what, r)
                       for what, r in self.changes if upper(r.path) not in text]           # each startup file once
            show = changes if everything else changes[:200]
            for what, r in show:
                print('  %-10s  %s%s' % (what, real(r.path), '/' if r.type == DIR else ''))
            if len(show) < len(changes):
                print('  ... and %d more (--all shows them)' % (len(changes) - len(show)))
        elif everything:
            for r in self.recs:
                print('  %9s  %s' % (r.size if r.type == FILE else '', r.path + ('/' if r.type == DIR else '')))
        files = [r for r in self.recs if r.type == FILE and not r.flags & OUT]
        print('%d files on the disk, %s. New data: %d files, %s.'
              % (len(files), size(sum(r.size for r in files)), len(self.fresh), size(sum(r.size for r in self.fresh))))
        if self.left:
            print('Left out: %d files and drawers (excluded, or taken out of the master).' % self.left)
        if self.still:
            print('NOTE: %d files are not given away any more, but older releases still have them.' % self.still)
        held = [x for x in source_skips(c.master, self.rev) if x in GROUPS and x not in c.skip]
        if held:
            print('NOTE: the machine that published this skips %s itself, so changes there never\n'
                  '      reach the master. Untick them there in Settings, or add them to "skip".' % ', '.join(held))
        if self.packed:
            print('NOTE: %d files are XPK packed on the master. Their contents cannot be checked here, and\n'
                  '      the users need xpkmaster.library and the packer to install them.' % self.packed)
        if self.private:
            print('\nLOOK AT THESE before you give them away ("exclude" leaves them out):')
            for p, why in self.private:
                print('  %s  (%s)' % (p, why))
            print()

    def write(self, comment):
        """Data first, then the catalog, then Package: until that is there, there is no
        new release."""
        c, n = self.cfg, self.pkg.last + 1
        revs = os.path.join(c.build, 'Revs')
        # Never clear up in a directory that is something else, such as a master.
        mark = os.path.join(c.build, '.setupsync-package')
        if not os.path.exists(mark):
            if os.path.exists(c.build) and os.listdir(c.build):
                raise Stop('%s is not empty, and not a package' % c.build)
            os.makedirs(c.build, exist_ok=True)
            write_file(mark, b'')
        os.makedirs(revs, exist_ok=True)
        for x in os.listdir(revs):                        # of a run that was stopped
            m = re.match(r'r(\d{6})\b', x)
            if m and int(m[1]) >= n:
                os.remove(os.path.join(revs, x))
        if not self.pkg.id:
            self.pkg.id = secrets.token_hex(4)
        write_file(os.path.join(revs, 'Ground'), ('Id=%s\n' % self.pkg.id).encode())
        try:
            with open(os.path.join(c.master, 'Master'), 'rb') as f:
                write_file(os.path.join(c.build, 'Master'), f.read())
        except OSError as e:
            raise Stop('Cannot copy "Master": %s' % e.strerror)
        limit, vol, f = c.split * 1048576, 0, None
        v = Volumes(c.master)
        try:
            for r in self.fresh:
                entry, _ = self.entry(v, r)
                if not f or (f.tell() > 64 and f.tell() + len(entry) > limit):
                    if f:
                        f.close()
                    vol += 1
                    if vol > 999:
                        raise Stop('More than 999 data files: make "split" larger')
                    f = open(vol_path(c.build, n, vol), 'wb')
                    stamp = b'r%06d' % n
                    f.write((b'ABKV\0\1' + struct.pack('>H', vol) + (stamp + b'-F').ljust(16, b'\0')
                             + stamp.ljust(16, b'\0') + b'F').ljust(64, b'\0'))
                r.rev, r.vol, r.off = n, vol, f.tell()
                f.write(entry)
        finally:
            v.close()
            if f:
                f.flush()
                os.fsync(f.fileno())
                f.close()
        now = datetime.datetime.now()
        when = now.strftime('%Y-%m-%d %H:%M:%S')
        write_file(os.path.join(revs, 'r%06d.txt' % n),
                   ('Machine=%s\nDate=%s\nComment=%s\nState=ok\n' % (c.name[:31], when, comment)).encode('latin-1'))
        write_catalog(cat_path(c.build, n), n, self.date, c.name, self.recs)
        check(c.build, n, n)
        total = sum(os.path.getsize(os.path.join(revs, x)) for x in os.listdir(revs) if x.startswith('r%06d' % n))
        self.pkg.revs.append((n, when, total, comment))
        write_file(self.pkg.path, self.pkg.render(c))


def check(top, rev, only=None):
    """Read back the files of one release; only: those whose data came with it."""
    v, n = Volumes(top), 0
    try:
        for r in read_catalog(cat_path(top, rev))[1]:
            if r.rev and (only is None or r.rev == only):
                v.entry(r)
                n += 1
    finally:
        v.close()
    return n


# --------------------------------------------------------------------- upload

def package_files(pkg):
    """What belongs to the package, Package itself last."""
    revs = sorted(x for x in os.listdir(os.path.join(pkg.top, 'Revs'))
                  if x == 'Ground' or (re.fullmatch(r'r\d{6}(\.cat|\.txt|-F\.\d{3})', x) and int(x[1:7]) <= pkg.last))
    return ['Master'] + ['Revs/' + x for x in revs] + ['Package']


def rsync(*args):
    try:
        return subprocess.run(['rsync', *args], stderr=subprocess.PIPE, universal_newlines=True)
    except FileNotFoundError:
        raise Stop('rsync is not installed')


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *a, **k):
        return None                                       # an Amiga cannot follow one to https


def check_web(cfg, files):
    """Can the users really fetch it?"""
    web = urllib.request.build_opener(NoRedirect)
    head = {'Cache-Control': 'no-cache'}
    if cfg.login:
        head['Authorization'] = 'Basic ' + base64.b64encode(cfg.login.encode('latin-1')).decode()
    try:
        for x in files:
            what = x
            r = urllib.request.Request(cfg.address + x, method='GET' if x == 'Package' else 'HEAD', headers=head)
            with web.open(r, timeout=30) as f:
                with open(os.path.join(cfg.build, x), 'rb') as mine:
                    good = f.read() == mine.read() if x == 'Package' else f.headers.get('Content-Length') == str(os.path.getsize(mine.name))
                if not good:
                    raise Stop('Uploaded, but %s%s is not the file that was sent. Is "address" the same place as "upload"?' % (cfg.address, x))
    except urllib.error.HTTPError as e:
        if e.code == 401 and cfg.login:
            raise Stop('Uploaded, but not checked over the web: the server does not accept the "login" in the settings.')
        if e.code == 401:
            print('NOTE: the server asks for a login, so this could not be checked over the web.\n'
                  'With a "login" in the settings it can be.')
            return
        raise Stop('Uploaded, but the users cannot fetch %s%s: %s %s' % (cfg.address, what, e.code, e.reason))
    except OSError as e:
        raise Stop('Uploaded, but %s cannot be reached from here: %s' % (cfg.address, e))
    print('Checked: all %d files can be fetched.' % len(files))


def upload(cfg):
    pkg = Package(cfg.build)
    if not pkg.last:
        raise Stop('There is no release yet')
    if not cfg.upload:
        raise Stop('"upload" is not set')
    to = cfg.upload.rstrip('/') + '/'
    with tempfile.TemporaryDirectory() as t:              # what is there already?
        p = rsync(to + 'Package', t + '/')
        if p.returncode == 0:
            there = Package(t)
            if there.id != pkg.id:
                raise Stop('Another package is at %s. Nothing was uploaded.' % to)
            if there.revs != pkg.revs[:there.last]:
                raise Stop('The package at %s has releases that are not in %s.\nNothing was uploaded.' % (to, cfg.build))
        elif p.returncode != 23 or 'No such file' not in p.stderr:
            raise Stop('Cannot reach %s\n%s' % (to, p.stderr.strip()))
    files = package_files(pkg)
    for part in (files[:-1], files[-1:]):                 # a user never sees half a release
        p = rsync('-rtR', '--mkpath', '--chmod=D755,F644', *[cfg.build + '/./' + x for x in part], to)
        if p.returncode:
            raise Stop('The upload failed, the old release is still the newest there. "upload" tries again.\n' + p.stderr.strip())
    print('Uploaded: release %d is the newest at %s' % (pkg.last, cfg.address or to))
    if cfg.address:
        check_web(cfg, files)


def lha(cfg, out):
    pkg = Package(cfg.build)
    if not pkg.last:
        raise Stop('There is no release yet')
    archive(out or '%s-%d.lha' % (cfg.name.replace(' ', ''), pkg.last),
            [(cfg.name + '/' + x, os.path.join(cfg.build, x)) for x in package_files(pkg)], True)


def archive(out, files, store):
    try:
        import make_lha
    except ImportError:
        raise Stop('make_lha.py is needed for this, it belongs beside package.py')
    out = os.path.abspath(out)
    tmp = out + '.tmp'
    try:
        make_lha.create(tmp, files, store=store)
        os.replace(tmp, out)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)
    print('%s, %s' % (out, size(os.path.getsize(out))))


README = """\
%(name)s
%(line)s

%(name)s is a whole Amiga disk. SetupSync installs it on an empty partition
from the network, and later brings what is new.

You need: an Amiga that runs, with a TCP/IP stack that is online, and an
empty, formatted partition for the new disk.

 1. Start SetupSync. If it asks for settings first, press "Deploy disk
    package..." in that window, else "Deploy disk..." in the main window.
 2. Install to:    the empty partition.
    Disk package:  Pick..., and choose the drawer that this text is in, or
    "%(drawer)s" in it.
 3. Go on... If you are asked for a name and password, use the ones you got.
 4. When it is ready, make the partition bootable (HDToolBox or a tool like
    it) and start from it.

To get what is new later: start SetupSync on the new disk and press Update...
What you changed yourself is never replaced without asking. "Never touch..."
in Settings is for files that updates should leave alone.

Please do not pass on the address or your password.
"""


def starter(cfg, out):
    """All that a new user needs. A login is not in it: everybody has their own."""
    if not os.path.isfile(cfg.program):
        raise Stop('SetupSync for the Amiga is not at %s. See "program" in the settings' % cfg.program)
    with open(cfg.program, 'rb') as f:
        data = f.read()
    m = re.search(rb'\$VER: SetupSync ([0-9.]+)', data)
    if data[:4] != b'\0\0\3\xf3' or not m:
        raise Stop('%s is not SetupSync for the Amiga' % cfg.program)
    if tuple(int(x) for x in m[1].split(b'.') if x) < (0, 4):
        raise Stop('%s is SetupSync %s, but disk packages need 0.4' % (cfg.program, m[1].decode()))
    if not Package(cfg.build).last:
        raise Stop('There is no release yet')
    top, drawer = cfg.name + '-Install', cfg.name + '-Web'
    with tempfile.TemporaryDirectory() as t:
        link(cfg, os.path.join(t, drawer), quiet=True)
        write_file(os.path.join(t, 'ReadMe'), (README % dict(name=cfg.name, line='=' * len(cfg.name), drawer=drawer)).encode('latin-1'))
        files = [(top + '/ReadMe', os.path.join(t, 'ReadMe')), (top + '/SetupSync', cfg.program)]
        if os.path.isfile(cfg.program + '.info'):
            files.append((top + '/SetupSync.info', cfg.program + '.info'))
        files.append(('%s/%s/Package' % (top, drawer), os.path.join(t, drawer, 'Package')))
        archive(out or top.replace(' ', '') + '.lha', files, False)
    print('SetupSync %s and the address. Give every user a login of their own beside it.' % m[1].decode())


def link(cfg, out, quiet=False):
    """A drawer with a small Package file that only says where the real one is."""
    if not cfg.address:
        raise Stop('"address" is not set')
    out = os.path.abspath(out or cfg.name)
    file = os.path.join(out, 'Package')
    if os.path.exists(file) and b'\nRelease=' in open(file, 'rb').read():
        raise Stop('%s is a real disk package' % out)
    os.makedirs(out, exist_ok=True)
    write_file(file, ('SetupSync package 1\nName=%s\nAddress=%s\nEnd\n' % (cfg.name, cfg.address)).encode('latin-1'))
    if not quiet:
        print('%s: give this drawer to the users, it is their "Disk package"' % out)


# ----------------------------------------------------------------------- main

def size(n):
    return '%d bytes' % n if n < 10240 else '%d KB' % (n // 1024) if n < 10485760 else '%.1f MB' % (n / 1048576)


def ask(question):
    try:
        return input(question + ' (y/n) ').strip().lower() in ('y', 'yes')
    except EOFError:
        return False


def release(cfg, a):
    plan = Plan(cfg, int(a.what) if a.what else None)
    if plan.pkg.last and not plan.changes:
        if plan.pkg.render(cfg) == plan.pkg.data:
            print('Nothing is new since release %d.' % plan.pkg.last)
            return
        print('No file is new since release %d, but the name, the address, the clock, what is skipped or the ignore list is.' % plan.pkg.last)
        if a.command == 'preview' or not (a.yes or ask('Change it in the package?')):
            return
        write_file(plan.pkg.path, plan.pkg.render(cfg))
    else:
        plan.show(a.all)
        if a.command == 'preview':
            return
        comment = ' '.join((a.message if a.message is not None else note(cfg.master, plan.rev)).split())
        try:
            comment.encode('latin-1')
        except UnicodeError:
            raise Stop('The comment has characters the Amiga does not know')
        comment = comment[:200]
        print('What is new: %s' % (comment or '(nothing said, see -m)'))
        up = cfg.upload and not a.no_upload
        if not (a.yes or ask('Make release %d%s?' % (plan.pkg.last + 1, ' and upload it to ' + cfg.upload if up else ''))):
            print('Nothing was made.')
            return
        plan.write(comment)
        print('Release %d is in %s' % (plan.pkg.last, cfg.build))
    if cfg.upload and not a.no_upload:
        upload(cfg)


def main():
    if sys.argv[1:] == ['example']:
        sys.stdout.write(EXAMPLE)
        return
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, usage=argparse.SUPPRESS)
    p.add_argument('settings')
    p.add_argument('command', choices=['preview', 'release', 'upload', 'lha', 'link', 'starter', 'check', 'list'])
    p.add_argument('what', nargs='?')
    p.add_argument('-m', dest='message')
    p.add_argument('--yes', action='store_true')
    p.add_argument('--no-upload', action='store_true')
    p.add_argument('--all', action='store_true')
    a = p.parse_args()
    cfg = Settings(a.settings)
    if a.what and (a.command not in ('preview', 'release', 'lha', 'link', 'starter') or (a.command not in ('lha', 'link', 'starter') and not re.fullmatch('[1-9][0-9]{0,5}', a.what))):
        raise Stop('What is "%s"?' % a.what)
    if a.command in ('preview', 'release'):
        release(cfg, a)
    elif a.command == 'upload':
        upload(cfg)
    elif a.command == 'lha':
        lha(cfg, a.what)
    elif a.command == 'link':
        link(cfg, a.what)
    elif a.command == 'starter':
        starter(cfg, a.what)
    else:
        pkg = Package(cfg.build)
        if not pkg.last:
            raise Stop('There is no release yet')
        for n, when, total, comment in pkg.revs:
            if a.command == 'check':
                print('release %d is good, %d files checked' % (n, check(cfg.build, n)))
            else:
                print('%4d  %s  %9s  %s' % (n, when, size(total), comment))


if __name__ == '__main__':
    try:
        main()
    except Stop as e:
        sys.exit('ERROR: %s' % e)
    except OSError as e:
        sys.exit('ERROR: %s' % e)
    except KeyboardInterrupt:
        sys.exit('Stopped.')
