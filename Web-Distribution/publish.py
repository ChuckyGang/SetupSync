#!/usr/bin/env python3
"""
A window for package.py: see what is new, write a comment, publish.

    publish.py                        the project that was open last
    publish.py mydisk.cfg             this one
    publish.py --shortcut mydisk.cfg  put an icon for it on the desktop

Needs Python 3.8 with Tk (Debian, Ubuntu, Mint: sudo apt install python3-tk) and
what package.py needs. See README.md.
"""
import os, queue, re, secrets, signal, subprocess, sys, threading

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import package

SECRET = re.compile(r'[0-9a-f]{16,}|a-long-secret-name')
LAST = os.path.join(os.environ.get('XDG_CONFIG_HOME') or os.path.expanduser('~/.config'), 'setupsync-publish')


# ------------------------------------------------------------- without a window

def change(text, values):
    """Set settings in the text of a settings file. All else in it stays, comments too."""
    lines = text.splitlines()
    for key, value in values.items():
        at = next((i for i, l in enumerate(lines) if re.match(re.escape(key) + r'\s*[=:]', l, re.I)), None)
        if at is None:
            at = len(lines)
            lines.append('')
        end = at + 1                                      # its lines: indented, comments may be between
        while end < len(lines) and (not lines[end].strip() or lines[end][0] in ' \t#;'):
            end += 1
        rest = [l for l in lines[at + 1:end] if not l.strip() or l[0] in '#;']
        if isinstance(value, list):
            new = [key + ' ='] + ['    ' + x for x in value]
        else:
            new = ('%s = %s' % (key, value)).rstrip().splitlines() or ['']
        lines[at:end] = new + rest
    return '\n'.join(lines) + '\n'


def save(path, text):
    """Only settings that package.py accepts get there. For the owner only: the address is secret."""
    tmp = path + '.new'
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8') as f:
            f.write(text)
        try:
            cfg = package.Settings(tmp)
        except package.Stop as e:
            raise package.Stop(str(e).replace(tmp + ': ', '').replace(tmp, path))
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)
    return cfg


def quoted(arg):
    """One argument of Exec= in a .desktop file."""
    arg = re.sub(r'(["`$\\])', r'\\\1', arg).replace('%', '%%')
    return '"%s"' % arg.replace('\\', '\\\\')


def shortcut(path):
    cfg = package.Settings(path)
    try:
        desk = subprocess.run(['xdg-user-dir', 'DESKTOP'], stdout=subprocess.PIPE, universal_newlines=True).stdout.strip()
    except OSError:
        desk = ''
    if not os.path.isdir(desk):
        desk = os.path.expanduser('~/Desktop')
    if not os.path.isdir(desk):
        raise package.Stop('There is no desktop directory')
    out = os.path.join(desk, 'Publish %s.desktop' % cfg.name)
    with open(out, 'w', encoding='utf-8') as f:
        f.write('[Desktop Entry]\nType=Application\nName=Publish %s\nComment=Make a release and upload it\n'
                'Exec=%s\nIcon=network-server\nTerminal=false\n'
                % (cfg.name, ' '.join(quoted(x) for x in ('python3', os.path.join(HERE, 'publish.py'), os.path.abspath(path)))))
    os.chmod(out, 0o755)
    try:                                                  # GNOME wants this as well
        subprocess.run(['gio', 'set', out, 'metadata::trusted', 'true'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError:
        pass
    return out


# ------------------------------------------------------------------ the windows

def windows():
    global tk, ttk, filedialog, messagebox
    try:
        import tkinter as tk
        from tkinter import filedialog, messagebox, ttk
    except ImportError:
        sys.exit('ERROR: Python has no Tk here. Debian, Ubuntu, Mint: sudo apt install python3-tk')


class Form:
    """The settings of a project, new or old."""
    ROWS = (('name', 'Name, as the users see it', ''),
            ('master', 'Master (it is only read)', 'dir'),
            ('build', 'Make the package in', 'dir'),
            ('address', 'Web address for the users', 'secret'),
            ('upload', 'Upload with rsync to', ''),
            ('login', 'Login to check it (name:password)', 'hidden'))

    def __init__(self, app, path):
        self.app, self.path = app, path
        try:
            with open(path, encoding='utf-8') as f:
                self.text = f.read()
        except FileNotFoundError:
            self.text = package.EXAMPLE
        self.new = not os.path.exists(path)
        w = self.w = tk.Toplevel(app.root)
        w.title('New project' if self.new else 'Settings')
        w.transient(app.root)
        box = ttk.Frame(w, padding=12)
        box.pack(fill='both', expand=True)
        box.columnconfigure(1, weight=1)
        now = self.read()
        self.v = {}
        for y, (key, label, extra) in enumerate(self.ROWS):
            ttk.Label(box, text=label).grid(row=y, column=0, sticky='w', padx=(0, 8), pady=3)
            self.v[key] = tk.StringVar(value=now[key])
            ttk.Entry(box, textvariable=self.v[key], width=62, show='*' if extra == 'hidden' else '').grid(row=y, column=1, sticky='ew')
            if extra == 'dir':
                ttk.Button(box, text='Pick...', command=lambda k=key: self.pick(k)).grid(row=y, column=2, padx=(6, 0))
            elif extra == 'secret':
                ttk.Button(box, text='New secret name', command=self.secret).grid(row=y, column=2, padx=(6, 0))
        y = len(self.ROWS)
        self.lists = {}
        for key, label in (('exclude', 'Never in the package\n(a path or pattern\non each line)'),
                           ('ignore', 'Installed, but never\nchanged by an update')):
            ttk.Label(box, text=label).grid(row=y, column=0, sticky='nw', pady=6)
            t = self.lists[key] = tk.Text(box, height=4, width=62)
            t.insert('1.0', '\n'.join(now[key].split('\n')))
            t.grid(row=y, column=1, columnspan=2, sticky='nsew', pady=4)
            box.rowconfigure(y, weight=1)
            y += 1
        ttk.Label(box, text='Updates skip these\non a new disk').grid(row=y, column=0, sticky='nw', pady=6)
        g = ttk.Frame(box)
        g.grid(row=y, column=1, columnspan=2, sticky='w', pady=4)
        self.skip = {}
        for i, x in enumerate(package.GROUPS):
            self.skip[x] = tk.BooleanVar(value=x.lower() in now['skip'].lower().replace(',', ' ').split())
            ttk.Checkbutton(g, text=x, variable=self.skip[x]).grid(row=i // 5, column=i % 5, sticky='w', padx=(0, 12))
        self.clock = tk.BooleanVar(value=now['clock'].strip().lower() == 'ignore')
        ttk.Checkbutton(box, text='Do not ask the users about a clock that is not set', variable=self.clock).grid(row=y + 1, column=1, columnspan=2, sticky='w')
        b = ttk.Frame(box)
        b.grid(row=y + 2, column=0, columnspan=3, sticky='e', pady=(12, 0))
        ttk.Button(b, text='Cancel', command=w.destroy).pack(side='left', padx=6)
        ttk.Button(b, text='Save', command=self.save).pack(side='left')

    def read(self):
        import configparser
        c = configparser.ConfigParser(interpolation=None, comment_prefixes=('# ', ';'))
        try:
            c.read_string(self.text)
            s = c['package']
        except (configparser.Error, KeyError):
            s = {}
        now = {k: s.get(k, '').strip() for k in ('name', 'master', 'build', 'address', 'upload', 'login', 'exclude', 'ignore', 'skip', 'clock')}
        if self.new:
            now.update(master='', build='~/packages/' + os.path.splitext(os.path.basename(self.path))[0], name='')
        return now

    def pick(self, key):
        d = filedialog.askdirectory(parent=self.w, initialdir=os.path.expanduser(self.v[key].get() or '~'))
        if d:
            self.v[key].set(d)

    def secret(self):
        """The same random name at the end of both. An old one is replaced, a directory is not."""
        if not self.new and not messagebox.askyesno('New secret name', 'Everybody who has the disk gets no more updates '
                                                    'until they have the new address.\n\nMake a new name?', parent=self.w, default='no'):
            return
        name = secrets.token_hex(16)
        for key, end in (('address', '/'), ('upload', '')):
            v = self.v[key].get().strip().rstrip('/')
            if SECRET.fullmatch(v.rsplit('/', 1)[-1]):
                v = v.rsplit('/', 1)[0]
            if v:
                self.v[key].set(v + '/' + name + end)

    def save(self):
        values = {k: v.get().strip() for k, v in self.v.items()}
        for k, t in self.lists.items():
            values[k] = [l.strip() for l in t.get('1.0', 'end').splitlines() if l.strip()]
        values['skip'] = ' '.join(x for x in package.GROUPS if self.skip[x].get())
        values['clock'] = 'ignore' if self.clock.get() else 'ask'
        a, b = (values[k].rstrip('/').rsplit('/', 1)[-1] for k in ('address', 'upload'))
        if values['address'] and values['upload'] and a != b and not messagebox.askyesno(
                'Settings', 'The web address ends with\n%s\nbut the upload goes to\n%s\n\nNormally both end with the same name. '
                'Save it like this?' % (a, b), parent=self.w, default='no'):
            return
        try:
            save(self.path, change(self.text, values))
        except (package.Stop, OSError) as e:
            messagebox.showerror('Settings', str(e), parent=self.w)
            return
        self.w.destroy()
        self.app.open(self.path)


class App:
    def __init__(self, path):
        self.root = r = tk.Tk(className='setupsync-publish')
        self.path = self.cfg = self.job = None
        self.lines = queue.Queue()
        self.rev = None
        r.title('Publish')
        r.geometry('860x600')
        r.minsize(560, 360)
        r.protocol('WM_DELETE_WINDOW', self.quit)
        bar = tk.Menu(r)
        self.m1, self.m2 = tk.Menu(bar, tearoff=False), tk.Menu(bar, tearoff=False)
        for text, f in (('New...', self.new), ('Open...', self.pick), ('Settings...', self.settings),
                        ('Icon on the desktop', self.icon), ('Quit', self.quit)):
            self.m1.add_command(label=text, command=f)
        for text, f in (('Upload again', lambda: self.run('upload')), ('Archive for a new user...', self.starter),
                        ('Check all releases', lambda: self.run('check')), ('List the releases', lambda: self.run('list'))):
            self.m2.add_command(label=text, command=f)
        bar.add_cascade(label='Project', menu=self.m1)
        bar.add_cascade(label='Package', menu=self.m2)
        help_ = tk.Menu(bar, tearoff=False)
        help_.add_command(label='Step by step', command=self.help)
        help_.add_command(label='The web server', command=lambda: self.help('THE WEB SERVER'))
        bar.add_cascade(label='Help', menu=help_)
        r.config(menu=bar)
        box = ttk.Frame(r, padding=10)
        box.pack(fill='both', expand=True)
        self.head = ttk.Label(box, font=('TkDefaultFont', 14, 'bold'))
        self.head.pack(anchor='w')
        self.state = ttk.Label(box)
        self.state.pack(anchor='w', pady=(2, 8))
        low = ttk.Frame(box)
        low.pack(side='bottom', fill='x', pady=(8, 0))
        mid = ttk.Frame(box)
        mid.pack(fill='both', expand=True)
        self.out = tk.Text(mid, wrap='word', state='disabled', font='TkFixedFont')
        roll = ttk.Scrollbar(mid, command=self.out.yview)
        self.out.config(yscrollcommand=roll.set)
        roll.pack(side='right', fill='y')
        self.out.pack(side='left', fill='both', expand=True)
        self.out.tag_config('bad', foreground='#b00000')
        ttk.Label(low, text='What is new, for the users:').pack(side='left')
        self.comment = tk.StringVar()
        self.entry = ttk.Entry(low, textvariable=self.comment)
        self.entry.pack(side='left', fill='x', expand=True, padx=8)
        self.look_b = ttk.Button(low, text='Look again', command=self.look)
        self.look_b.pack(side='left', padx=(0, 8))
        self.go_b = ttk.Button(low, text='Publish', command=self.publish)
        self.go_b.pack(side='left')
        self.buttons()
        if path:
            r.after(50, lambda: self.open(path))
        else:
            self.state.config(text='Project > New... makes a project, Project > Open... opens a settings file.')

    # -- the project

    def open(self, path):
        try:
            self.cfg = package.Settings(path)
        except package.Stop as e:
            messagebox.showerror('Publish', str(e), parent=self.root)
            return
        self.path = os.path.abspath(path)
        try:
            os.makedirs(os.path.dirname(LAST), exist_ok=True)
            with open(LAST, 'w') as f:
                f.write(self.path + '\n')
        except OSError:
            pass
        self.root.title('Publish ' + self.cfg.name)
        self.head.config(text=self.cfg.name)
        self.look()

    def pick(self):
        f = filedialog.askopenfilename(parent=self.root, title='Settings file', filetypes=[('Settings', '*.cfg'), ('All', '*')],
                                       initialdir=os.path.dirname(self.path or os.path.expanduser('~/packages/')))
        if f:
            self.open(f)

    def new(self):
        os.makedirs(os.path.expanduser('~/packages'), exist_ok=True)
        f = filedialog.asksaveasfilename(parent=self.root, title='Settings file of the new project', defaultextension='.cfg',
                                         initialdir=os.path.expanduser('~/packages'), filetypes=[('Settings', '*.cfg')], confirmoverwrite=False)
        if f and os.path.exists(f):
            messagebox.showerror('New project', '%s is there already. Use Open...' % f, parent=self.root)
        elif f:
            Form(self, f)

    def settings(self):
        Form(self, self.path)

    def help(self, part=None):
        try:
            with open(os.path.join(HERE, 'HOWTO.txt'), encoding='utf-8') as f:
                text = f.read()
        except OSError as e:
            messagebox.showerror('Help', str(e), parent=self.root)
            return
        w = tk.Toplevel(self.root)
        w.title('Step by step')
        t = tk.Text(w, width=76, height=36, wrap='word', font='TkFixedFont', padx=10, pady=8)
        roll = ttk.Scrollbar(w, command=t.yview)
        t.config(yscrollcommand=roll.set)
        roll.pack(side='right', fill='y')
        t.pack(side='left', fill='both', expand=True)
        t.tag_config('head', font=('TkDefaultFont', 12, 'bold'))
        for l in text.splitlines(True):
            t.insert('end', l, 'head' if re.fullmatch('[A-Z][A-Z ,]+', l.strip()) else ())
        if part:
            t.yview('%d.0' % (text.split('\n').index(part) + 1))
        # Commands can be copied from it, but nothing written in it.
        t.bind('<Key>', lambda e: None if e.state & 4 or e.keysym in ('Up', 'Down', 'Prior', 'Next', 'Home', 'End') else 'break')
        for x in ('<<Paste>>', '<<Cut>>', '<<PasteSelection>>'):
            t.bind(x, lambda e: 'break')
        t.focus_set()

    def icon(self):
        try:
            messagebox.showinfo('Icon', 'Made: ' + shortcut(self.path), parent=self.root)
        except (package.Stop, OSError) as e:
            messagebox.showerror('Icon', str(e), parent=self.root)

    def starter(self):
        f = filedialog.asksaveasfilename(parent=self.root, title='Archive for a new user', defaultextension='.lha',
                                         initialdir=os.path.dirname(self.path), initialfile=self.cfg.name.replace(' ', '') + '-Install.lha')
        if f:
            self.run('starter', f)

    # -- work: package.py does it, its lines come in here

    def buttons(self, ready=False):
        idle = self.job is None
        self.look_b.state(['!disabled' if idle and self.path else 'disabled'])
        self.go_b.state(['!disabled' if idle and ready else 'disabled'])
        for menu, always in ((self.m1, ('New...', 'Open...', 'Quit')), (self.m2, ())):
            for i in range(menu.index('end') + 1):
                name = menu.entrycget(i, 'label')
                menu.entryconfig(i, state='normal' if name == 'Quit' or (idle and (self.path or name in always)) else 'disabled')

    def write(self, text, *tags):
        self.out.config(state='normal')
        self.out.insert('end', text, tags)
        self.out.see('end')
        self.out.config(state='disabled')

    def run(self, *args, done=None, clear=True):
        if self.job:
            return
        if clear:
            self.out.config(state='normal')
            self.out.delete('1.0', 'end')
            self.out.config(state='disabled')
        self.text, self.done = '', done
        # No terminal: ssh must not wait for a password that nobody can type.
        self.job = subprocess.Popen([sys.executable, '-B', '-u', os.path.join(HERE, 'package.py'), self.path, *args],
                                    stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True,
                                    universal_newlines=True, errors='replace')
        self.buttons()
        threading.Thread(target=self.reader, args=(self.job,), daemon=True).start()
        self.root.after(50, self.poll)

    def reader(self, job):
        for l in job.stdout:
            self.lines.put(l)
        self.lines.put(job.wait())

    def poll(self):
        try:
            while True:
                l = self.lines.get_nowait()
                if isinstance(l, int):
                    self.job, done = None, self.done
                    self.buttons()
                    if done:
                        done(l == 0)
                    return
                self.text += l
                self.write(l, *(('bad',) if re.match('ERROR|NOTE|LOOK AT', l) else ()))
        except queue.Empty:
            self.root.after(100, self.poll)

    def look(self):
        self.state.config(text='Reading the master...')
        self.run('preview', done=self.looked)

    def looked(self, good):
        m = re.search(r': release (\d+), from revision (\d+) of ', self.text)
        self.rev, last = (m[2] if m else None), 0
        try:
            last = package.Package(self.cfg.build).last
        except (package.Stop, OSError):
            pass
        out = 'Release %d is the newest.' % last if last else 'There is no release yet.'
        ready = good and 'Nothing is new' not in self.text
        if not good:
            out += ' It cannot be published now, see below.'
        elif self.rev:
            out += ' Revision %s of the master is ready to be release %s.' % (self.rev, m[1])
            self.comment.set(package.note(self.cfg.master, int(self.rev)))
        elif ready:
            out += ' Only the settings of the package are new.'
        else:
            out += ' Nothing is new in the master.'
        self.state.config(text=out)
        self.go_b.config(text='Publish release ' + m[1] if m else 'Publish')
        self.buttons(ready)
        self.out.see('1.0')

    def publish(self):
        where = 'and uploaded to\n' + self.cfg.upload if self.cfg.upload else '(it is not uploaded: "Upload" is empty)'
        if not messagebox.askyesno('Publish', 'The release is made %s\n\nIt cannot be taken back. Go on?' % where, parent=self.root):
            return
        self.state.config(text='Publishing...')
        # Exactly the revision that was shown, also if the master got a newer one since.
        self.run('release', *([self.rev] if self.rev else []), '--yes', '-m', self.comment.get(), done=self.published)

    def published(self, good):
        try:
            last = package.Package(self.cfg.build).last
        except (package.Stop, OSError):
            last = 0
        if good:
            self.state.config(text='Done. Release %d is the newest.' % last)
            self.comment.set('')
        else:
            self.state.config(text='It did not work, see below. If only the upload failed: Package > Upload again.')
        self.go_b.config(text='Publish')

    def quit(self):
        if self.job:
            if not messagebox.askyesno('Publish', 'It is still working. Stop it?', parent=self.root, default='no'):
                return
            try:
                os.killpg(self.job.pid, signal.SIGINT)
            except (OSError, AttributeError):
                pass
        self.root.destroy()


def main():
    args = sys.argv[1:]
    if args[:1] in (['-h'], ['--help']):
        print(__doc__.strip())
        return
    if args[:1] == ['--shortcut'] and len(args) == 2:
        print('Made: ' + shortcut(args[1]))
        return
    if len(args) > 1:
        sys.exit(__doc__.strip())
    path = args[0] if args else None
    if not path:
        try:
            with open(LAST) as f:
                path = f.read().strip()
        except OSError:
            pass
        if path and not os.path.exists(path):
            path = None
    windows()
    App(path).root.mainloop()


if __name__ == '__main__':
    try:
        main()
    except (package.Stop, OSError) as e:
        sys.exit('ERROR: %s' % e)
